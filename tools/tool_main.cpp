// The bootstrap every tool whose implementation is Oskel ships.
//
// One source is compiled once per tool (`OSKEL_TOOL_BINDGEN`,
// `OSKEL_TOOL_OSKELP`, `OSKEL_TOOL_OSKELDOC`), so the path logic has a single
// copy and every tool gets the same engine lookup, source-tree lookup and
// argument forwarding. The executable only locates `oskel` and the tool's
// source tree, then replaces itself with `oskel --no-jit <main.oskl> <args>`:
// the implementation of each tool is Oskel, and no C++ copy of it exists.

#include "tool_launcher.h"

#ifndef OSKEL_TOOL_BUILD_SOURCE_DIR
#define OSKEL_TOOL_BUILD_SOURCE_DIR nullptr
#endif

#if defined(OSKEL_TOOL_BINDGEN)
constexpr oskel_tool_launcher::Config kConfig{
    "bindgen", "OSKEL_BINDGEN_SOURCE_DIR", OSKEL_TOOL_BUILD_SOURCE_DIR, "bindgen/main.oskl", true};
#elif defined(OSKEL_TOOL_OSKELP)
constexpr oskel_tool_launcher::Config kConfig{
    "oskelp", "OSKELP_SOURCE_DIR", OSKEL_TOOL_BUILD_SOURCE_DIR, "oskelp/main.oskl", false};
#elif defined(OSKEL_TOOL_OSKELDOC)
constexpr oskel_tool_launcher::Config kConfig{
    "oskeldoc", "OSKELDOC_SOURCE_DIR", OSKEL_TOOL_BUILD_SOURCE_DIR, "oskeldoc/main.oskl", false};
#else
#error "define OSKEL_TOOL_BINDGEN, OSKEL_TOOL_OSKELP or OSKEL_TOOL_OSKELDOC"
#endif

int main(int argc, char** argv) { return oskel_tool_launcher::run(argc, argv, kConfig); }
