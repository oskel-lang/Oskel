#!/usr/bin/env sh
# Builds the development engine into build/oskel, the host compiler into
# build/oskelc, the binding generator into build/bindgen, the linter into
# build/oskelint, the formatter into build/oskel-fmt and the language server
# into build/oskel-lsp.
# Usage: ./build.sh
#   CXX=clang++ ./build.sh
#   CXXFLAGS="-O0 -g" ./build.sh

set -eu

cd "$(dirname "$0")"

if [ -z "${CXX:-}" ]; then
    if command -v g++ >/dev/null 2>&1; then
        CXX=g++
    elif command -v clang++ >/dev/null 2>&1; then
        CXX=clang++
    else
        echo "error: no C++ compiler found; set CXX or install g++/clang++" >&2
        exit 1
    fi
fi

CXXFLAGS=${CXXFLAGS:--O2}

mkdir -p build

# TLS is optional: `std/internal/tls.oskl` binds the `oskel_tls_*` bridge, and
# the bridge is the only file that includes OpenSSL. Build it into the same
# `build/tls` layout CMake uses, so the engine finds it without an environment
# variable. A checkout without OpenSSL keeps the rest of the engine usable.
TLS_CFLAGS=""
TLS_LIBS=""
TLS_BUILD_DEFINE=""
if command -v pkg-config >/dev/null 2>&1 && pkg-config --exists openssl; then
    TLS_CFLAGS=$(pkg-config --cflags openssl)
    TLS_LIBS=$(pkg-config --libs openssl)
    CC=${CC:-cc}
    mkdir -p build/tls
    case "$(uname -s)" in
        Darwin)
            TLS_SHARED="-dynamiclib"
            TLS_NAME="liboskel_tls.dylib"
            TLS_RPATH="-Wl,-rpath,@loader_path"
            ;;
        *)
            TLS_SHARED="-shared"
            TLS_NAME="liboskel_tls.so"
            TLS_RPATH="-Wl,--disable-new-dtags,-rpath,\$ORIGIN"
            ;;
    esac
    # shellcheck disable=SC2086
    "$CC" -std=c11 -fPIC $TLS_CFLAGS $TLS_SHARED $TLS_RPATH -o "build/tls/$TLS_NAME" \
        bindings/tls/tls_shim.c $TLS_LIBS
    TLS_BUILD_DEFINE="-DOSKEL_TLS_LIBDIR_BUILD=\"$PWD/build/tls\""
fi

# SDL3 is optional: `std/internal/sdl.oskl` binds it, and the development engine must
# have the library loaded for `dlsym(RTLD_DEFAULT)` to resolve its symbols.
# `--as-needed` would drop a shared library nothing references at link time, so
# Linux forces it in; on macOS a linked dylib stays loaded.
SDL3_CFLAGS=""
SDL3_LIBS=""
if command -v pkg-config >/dev/null 2>&1 && pkg-config --exists sdl3; then
    SDL3_CFLAGS=$(pkg-config --cflags sdl3)
    SDL3_LIBS=$(pkg-config --libs sdl3)
    if [ "$(uname -s)" = "Linux" ]; then
        SDL3_LIBS="-Wl,--no-as-needed $SDL3_LIBS"
    fi
fi

# The engine's sources split in three, exactly as CMakeLists.txt splits them.
# The directory a file lives in is its classification, so a new file needs no
# edit here (and no edit to CMake, which globs the same directories):
#
#   core       - Value, the cycle collector, the platform layer. Shared.
#   front end  - lexer, parser, bytecode compiler and the AOT backend. `oskelc`
#                links core + front end, so the shipped compiler carries no
#                interpreter (DEVELOPMENT.md §2, toolchain boundary).
#   runtime    - the VM, the operators, the builtins, the FFI marshalling, the
#                case tables and the JIT. Only `oskel` links these.
FRONTEND_SOURCES=""
for source in src/core/*.cpp src/frontend/*.cpp src/frontend/native/*.cpp; do
    # The C ABI over the front end is its own shared library (CMake's
    # `oskel_frontend_c`), so it must not land in the compiler's archive: it
    # pulls the LSP helpers in and every tool would carry it unused.
    if [ "$source" = "src/frontend/frontend_c.cpp" ]; then
        continue
    fi
    FRONTEND_SOURCES="$FRONTEND_SOURCES $source"
done
RUNTIME_SOURCES=""
for source in src/runtime/*.cpp src/runtime/jit/*.cpp; do
    RUNTIME_SOURCES="$RUNTIME_SOURCES $source"
done

# shellcheck disable=SC2086
"$CXX" -std=c++17 $CXXFLAGS -Wall -Wextra -Iinclude -Isrc $SDL3_CFLAGS $TLS_BUILD_DEFINE -o build/oskel \
    src/main.cpp $FRONTEND_SOURCES $RUNTIME_SOURCES $SDL3_LIBS
echo "Built build/oskel"

# The host compiler: the same front end, no interpreter.
# shellcheck disable=SC2086
"$CXX" -std=c++17 $CXXFLAGS -Wall -Wextra -Iinclude -Isrc $TLS_BUILD_DEFINE -o build/oskelc \
    src/oskelc.cpp $FRONTEND_SOURCES
echo "Built build/oskelc"

# The project's own linker: the same front end, no interpreter. It closes the
# object `oskel build --emit-object` writes (PHASE 10.1).
# shellcheck disable=SC2086
"$CXX" -std=c++17 $CXXFLAGS -Wall -Wextra -Iinclude -Isrc -o build/oskelld \
    src/oskelld.cpp $FRONTEND_SOURCES
echo "Built build/oskelld"

# The binding generator: the implementation is the Oskel program in
# tools/bindgen/src. This shared bootstrap finds `oskel` and runs the VM on it;
# it links no engine code.
# shellcheck disable=SC2086
"$CXX" -std=c++17 $CXXFLAGS -Wall -Wextra -Iinclude -Isrc -DOSKEL_TOOL_BINDGEN -o build/bindgen tools/tool_main.cpp
echo "Built build/bindgen"

# The project and package manager: the implementation is the Oskel program in
# tools/oskelp/src. This shared bootstrap finds `oskel` and runs the VM on it;
# it links no engine code.
"$CXX" -std=c++17 $CXXFLAGS -Wall -Wextra -Iinclude -Isrc -DOSKEL_TOOL_OSKELP -o build/oskelp tools/tool_main.cpp
echo "Built build/oskelp"

# The documentation generator: also an Oskel program in tools/oskeldoc/src, and
# also the shared bootstrap, which links no engine code.
"$CXX" -std=c++17 $CXXFLAGS -Wall -Wextra -Iinclude -Isrc -DOSKEL_TOOL_OSKELDOC -o build/oskeldoc tools/tool_main.cpp
echo "Built build/oskeldoc"

# The linter. Unlike the two tools above it links the engine, because its rule
# asks `registerBuiltins` which names are builtins instead of keeping a second
# list. It never runs a program, so `oskelc` stays interpreter-free.
# shellcheck disable=SC2086
"$CXX" -std=c++17 $CXXFLAGS -Wall -Wextra -Iinclude -Isrc -o build/oskelint \
    tools/oskelint.cpp tools/oskelint_main.cpp tools/toml.cpp $FRONTEND_SOURCES $RUNTIME_SOURCES $SDL3_LIBS
echo "Built build/oskelint"

# The formatter. It shares the compiler's token stream (`lexWithTrivia`) and
# links the front end only, so it carries no VM.
# shellcheck disable=SC2086
"$CXX" -std=c++17 $CXXFLAGS -Wall -Wextra -Iinclude -Isrc -o build/oskel-fmt \
    tools/oskel_fmt_main.cpp $FRONTEND_SOURCES
echo "Built build/oskel-fmt"

# The language server. It shares the front end with the compiler and the
# formatter, so an editor sees the same diagnostics and the same layout.
# shellcheck disable=SC2086
"$CXX" -std=c++17 $CXXFLAGS -Wall -Wextra -Iinclude -Isrc -o build/oskel-lsp \
    tools/oskel_lsp_main.cpp tools/lsp_json.cpp tools/lsp_completion.cpp \
    tools/lsp_project.cpp -Itools $FRONTEND_SOURCES
echo "Built build/oskel-lsp"
