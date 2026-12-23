// `bindgen`: bootstrap for the Oskel implementation of the binding generator.
//
// The implementation lives in `tools/bindgen/src/bindgen/*.oskl`. Like `oskelp`
// and `oskeldoc`, this executable only locates the engine and that source tree,
// then replaces itself with `oskel --no-jit <main.oskl> <args...>`: there is one
// implementation of the tool, written in Oskel, and no C++ copy of the parser.

#include "tool_launcher.h"

int main(int argc, char** argv) {
#ifdef BINDGEN_BUILD_SOURCE_DIR
  const oskel_tool_launcher::Config config{"bindgen", "OSKEL_BINDGEN_SOURCE_DIR",
                                           BINDGEN_BUILD_SOURCE_DIR, "bindgen/main.oskl", true};
#else
  const oskel_tool_launcher::Config config{"bindgen", "OSKEL_BINDGEN_SOURCE_DIR", nullptr,
                                           "bindgen/main.oskl", true};
#endif
  return oskel_tool_launcher::run(argc, argv, config);
}
