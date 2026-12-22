#pragma once

#include <stdint.h>

// The C bridge the standard TLS backend ships with.
//
// `std/internal/tls.oskl` binds these six functions. The shim is the only
// place that includes OpenSSL: it links `libssl`/`libcrypto` statically and is
// itself loaded lazily from `lib/oskel/tls`, the same shape the UI bundle uses
// for `skia_shim`. A program never links OpenSSL directly.
//
// A session owns its `SSL_CTX` and `SSL`, and the socket descriptor stays the
// caller's. `oskel_tls_read` answers the number of bytes read, `0` when the
// peer closed and a negative value on failure (`-2` is a socket timeout); the
// last error text is available through `oskel_tls_last_error`.
#ifdef __cplusplus
extern "C" {
#endif

typedef struct OskelTls OskelTls;

OskelTls* oskel_tls_connect(int64_t fd, const char* host, int verify, const char* ca_file,
                            char* error, int error_size);

OskelTls* oskel_tls_accept(int64_t fd, const char* certificate, const char* private_key,
                           char* error, int error_size);

int oskel_tls_read(OskelTls* session, void* buffer, int size);

int oskel_tls_write(OskelTls* session, const void* buffer, int size);

const char* oskel_tls_last_error(OskelTls* session);

void oskel_tls_close(OskelTls* session);

#ifdef __cplusplus
}
#endif
