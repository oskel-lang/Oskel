# Static OpenSSL for the bundled TLS bridge. The DLL CRT keeps the archive
# compatible with the `/MD` shim and the static Skia port.
set(VCPKG_TARGET_ARCHITECTURE x64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE static)
