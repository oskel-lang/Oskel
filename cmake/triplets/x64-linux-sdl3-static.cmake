# Static SDL3 for the optional `--static-ui` bundle. The executable links it
# instead of the shared `libSDL3.so`, so it must be an archive. The CRT is the
# host's and therefore irrelevant on Linux; X11 and the other window-system
# libraries stay dynamic and are named by `ui_static_flags.txt`.
set(VCPKG_TARGET_ARCHITECTURE x64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE static)
set(VCPKG_CMAKE_SYSTEM_NAME Linux)
