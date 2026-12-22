# Static OpenSSL for the bundled TLS bridge. The bridge links it into
# `liboskel_tls.so`, so the release ships one file and no OpenSSL runtime.
set(VCPKG_TARGET_ARCHITECTURE x64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE static)
set(VCPKG_CMAKE_SYSTEM_NAME Linux)
# A static OpenSSL is linked into the TLS bridge, which is a shared object on
# this target, so every object it carries must be position independent.
set(VCPKG_C_FLAGS "${VCPKG_C_FLAGS} -fPIC")
set(VCPKG_CXX_FLAGS "${VCPKG_CXX_FLAGS} -fPIC")
