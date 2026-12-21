# Static SDL3 for the optional `--static-ui` bundle. The DLL CRT keeps the
# archive compatible with the static Skia port and the `/MD` executable link.
set(VCPKG_TARGET_ARCHITECTURE x64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE static)
