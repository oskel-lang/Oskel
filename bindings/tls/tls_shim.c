#include "tls_shim.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <winsock2.h>
#endif

#include <openssl/err.h>
#include <openssl/ssl.h>
#include <openssl/x509v3.h>

struct OskelTls {
  SSL_CTX* context;
  SSL* ssl;
  char error[512];
};

// A blocking socket with `SO_RCVTIMEO`/`SO_SNDTIMEO` reports the expiry as a
// system error, not a TLS alert. Winsock has its own code for it.
static int socket_timed_out(void) {
#ifdef _WIN32
  int code = WSAGetLastError();
  return code == WSAETIMEDOUT || code == WSAEWOULDBLOCK;
#else
  return errno == EAGAIN || errno == EWOULDBLOCK;
#endif
}

static void clear_error(char* error, int size) {
  if (error != NULL && size > 0) error[0] = '\0';
}

static void write_error(char* error, int size, const char* text) {
  if (error == NULL || size <= 0) return;
  if (text == NULL || text[0] == '\0') text = "the TLS operation failed";
  snprintf(error, (size_t)size, "%s", text);
}

static void set_session_error(OskelTls* session, const char* fallback) {
  unsigned long code = ERR_get_error();
  if (code != 0) {
    ERR_error_string_n(code, session->error, sizeof(session->error));
    return;
  }
  write_error(session->error, (int)sizeof(session->error), fallback);
}

static void report_failure(OskelTls* session, char* error, int size) {
  const char* text = session->error[0] != '\0' ? session->error : "the TLS operation failed";
  write_error(error, size, text);
}

static OskelTls* new_session(void) {
  OskelTls* session = (OskelTls*)calloc(1, sizeof(OskelTls));
  return session;
}

static void free_session(OskelTls* session) {
  if (session == NULL) return;
  if (session->ssl != NULL) SSL_free(session->ssl);
  if (session->context != NULL) SSL_CTX_free(session->context);
  free(session);
}

static int configure_context(OskelTls* session, int verify, const char* ca_file, char* error,
                             int size) {
  session->context = SSL_CTX_new(TLS_client_method());
  if (session->context == NULL) {
    set_session_error(session, "cannot create the TLS context");
    report_failure(session, error, size);
    return 0;
  }
  SSL_CTX_set_min_proto_version(session->context, TLS1_2_VERSION);
  SSL_CTX_set_mode(session->context, SSL_MODE_AUTO_RETRY);
  if (verify != 0) {
    SSL_CTX_set_verify(session->context, SSL_VERIFY_PEER, NULL);
    if (ca_file != NULL && ca_file[0] != '\0') {
      if (SSL_CTX_load_verify_locations(session->context, ca_file, NULL) != 1) {
        set_session_error(session, "cannot load the certificate authority file");
        report_failure(session, error, size);
        return 0;
      }
    } else if (SSL_CTX_set_default_verify_paths(session->context) != 1) {
      set_session_error(session, "cannot load the system certificate authorities");
      report_failure(session, error, size);
      return 0;
    }
  } else {
    SSL_CTX_set_verify(session->context, SSL_VERIFY_NONE, NULL);
  }
  return 1;
}

OskelTls* oskel_tls_connect(int64_t fd, const char* host, int verify, const char* ca_file,
                            char* error, int error_size) {
  clear_error(error, error_size);
  ERR_clear_error();
  if (host == NULL || host[0] == '\0') {
    write_error(error, error_size, "the TLS host name is empty");
    return NULL;
  }
  if (OPENSSL_init_ssl(OPENSSL_INIT_LOAD_SSL_STRINGS | OPENSSL_INIT_LOAD_CRYPTO_STRINGS, NULL) !=
      1) {
    write_error(error, error_size, "cannot initialise OpenSSL");
    return NULL;
  }
  OskelTls* session = new_session();
  if (session == NULL) {
    write_error(error, error_size, "out of memory");
    return NULL;
  }
  if (!configure_context(session, verify, ca_file, error, error_size)) {
    free_session(session);
    return NULL;
  }
  session->ssl = SSL_new(session->context);
  if (session->ssl == NULL) {
    set_session_error(session, "cannot create the TLS session");
    report_failure(session, error, error_size);
    free_session(session);
    return NULL;
  }
  if (SSL_set_fd(session->ssl, (int)fd) != 1) {
    set_session_error(session, "cannot attach the socket to the TLS session");
    report_failure(session, error, error_size);
    free_session(session);
    return NULL;
  }
  if (SSL_set_tlsext_host_name(session->ssl, host) != 1) {
    set_session_error(session, "cannot set the TLS server name");
    report_failure(session, error, error_size);
    free_session(session);
    return NULL;
  }
  if (verify != 0) {
    X509_VERIFY_PARAM* param = SSL_get0_param(session->ssl);
    if (param != NULL && X509_VERIFY_PARAM_set1_host(param, host, 0) != 1) {
      write_error(session->error, (int)sizeof(session->error),
                  "cannot set the TLS verification host");
      report_failure(session, error, error_size);
      free_session(session);
      return NULL;
    }
  }
  for (;;) {
    int result = SSL_connect(session->ssl);
    if (result == 1) break;
    int reason = SSL_get_error(session->ssl, result);
    if ((reason == SSL_ERROR_WANT_READ || reason == SSL_ERROR_WANT_WRITE) && !socket_timed_out()) {
      continue;
    }
    if (socket_timed_out()) {
      write_error(session->error, (int)sizeof(session->error), "the TLS handshake timed out");
    } else {
      set_session_error(session, "the TLS handshake failed");
    }
    report_failure(session, error, error_size);
    free_session(session);
    return NULL;
  }
  if (verify != 0) {
    long verification = SSL_get_verify_result(session->ssl);
    if (verification != X509_V_OK) {
      write_error(session->error, (int)sizeof(session->error),
                  X509_verify_cert_error_string(verification));
      report_failure(session, error, error_size);
      free_session(session);
      return NULL;
    }
  }
  return session;
}

OskelTls* oskel_tls_accept(int64_t fd, const char* certificate, const char* private_key,
                           char* error, int error_size) {
  clear_error(error, error_size);
  ERR_clear_error();
  if (certificate == NULL || private_key == NULL) {
    write_error(error, error_size, "the TLS certificate or key is missing");
    return NULL;
  }
  if (OPENSSL_init_ssl(OPENSSL_INIT_LOAD_SSL_STRINGS | OPENSSL_INIT_LOAD_CRYPTO_STRINGS, NULL) !=
      1) {
    write_error(error, error_size, "cannot initialise OpenSSL");
    return NULL;
  }
  OskelTls* session = new_session();
  if (session == NULL) {
    write_error(error, error_size, "out of memory");
    return NULL;
  }
  session->context = SSL_CTX_new(TLS_server_method());
  if (session->context == NULL) {
    set_session_error(session, "cannot create the TLS context");
    report_failure(session, error, error_size);
    free_session(session);
    return NULL;
  }
  SSL_CTX_set_min_proto_version(session->context, TLS1_2_VERSION);
  SSL_CTX_set_mode(session->context, SSL_MODE_AUTO_RETRY);
  if (SSL_CTX_use_certificate_chain_file(session->context, certificate) != 1 ||
      SSL_CTX_use_PrivateKey_file(session->context, private_key, SSL_FILETYPE_PEM) != 1 ||
      SSL_CTX_check_private_key(session->context) != 1) {
    set_session_error(session, "cannot load the TLS certificate or key");
    report_failure(session, error, error_size);
    free_session(session);
    return NULL;
  }
  session->ssl = SSL_new(session->context);
  if (session->ssl == NULL || SSL_set_fd(session->ssl, (int)fd) != 1) {
    set_session_error(session, "cannot attach the socket to the TLS session");
    report_failure(session, error, error_size);
    free_session(session);
    return NULL;
  }
  for (;;) {
    int result = SSL_accept(session->ssl);
    if (result == 1) break;
    int reason = SSL_get_error(session->ssl, result);
    if ((reason == SSL_ERROR_WANT_READ || reason == SSL_ERROR_WANT_WRITE) && !socket_timed_out()) {
      continue;
    }
    if (socket_timed_out()) {
      write_error(session->error, (int)sizeof(session->error), "the TLS handshake timed out");
    } else {
      set_session_error(session, "the TLS handshake failed");
    }
    report_failure(session, error, error_size);
    free_session(session);
    return NULL;
  }
  return session;
}

int oskel_tls_read(OskelTls* session, void* buffer, int size) {
  if (session == NULL || buffer == NULL || size <= 0) return -1;
  ERR_clear_error();
  int result = SSL_read(session->ssl, buffer, size);
  if (result > 0) return result;
  int reason = SSL_get_error(session->ssl, result);
  if (reason == SSL_ERROR_ZERO_RETURN) return 0;
  if (reason == SSL_ERROR_SYSCALL) {
    if (result == 0) return 0;
    if (socket_timed_out()) return -2;
  }
  if (reason == SSL_ERROR_WANT_READ || reason == SSL_ERROR_WANT_WRITE) {
    return socket_timed_out() ? -2 : -1;
  }
  set_session_error(session, "the TLS read failed");
  return -1;
}

int oskel_tls_write(OskelTls* session, const void* buffer, int size) {
  if (session == NULL || buffer == NULL || size < 0) return -1;
  ERR_clear_error();
  const unsigned char* bytes = (const unsigned char*)buffer;
  int total = 0;
  while (total < size) {
    int result = SSL_write(session->ssl, bytes + total, size - total);
    if (result > 0) {
      total += result;
      continue;
    }
    int reason = SSL_get_error(session->ssl, result);
    if (reason == SSL_ERROR_WANT_READ || reason == SSL_ERROR_WANT_WRITE) continue;
    if (reason == SSL_ERROR_SYSCALL && socket_timed_out()) {
      write_error(session->error, (int)sizeof(session->error), "the TLS write timed out");
      return total > 0 ? total : -2;
    }
    set_session_error(session, "the TLS write failed");
    return total > 0 ? total : -1;
  }
  return total;
}

const char* oskel_tls_last_error(OskelTls* session) {
  if (session == NULL) return "the TLS session is closed";
  return session->error;
}

void oskel_tls_close(OskelTls* session) {
  if (session == NULL) return;
  if (session->ssl != NULL) SSL_shutdown(session->ssl);
  free_session(session);
}
