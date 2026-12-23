# bash completion for oskel
#
# The command lists follow `oskel --help` and `oskelc --help`; `oskel build`
# forwards its options to `oskelc`, so both surfaces are offered there.

_oskel_commands="build fmt"
_oskel_targets="x86_64-linux-sysv linux-x64 x86_64-windows-win64 windows-x64 x86_64-macos-sysv macos-x64 aarch64-macos-aapcs64 macos-arm64 x86_64-freestanding-sysv baremetal-x64 wasm32-freestanding-wasm wasm32"

_oskel() {
  local cur prev command
  cur="${COMP_WORDS[COMP_CWORD]}"
  prev="${COMP_WORDS[COMP_CWORD - 1]}"
  command="${COMP_WORDS[1]}"
  COMPREPLY=()

  case "$prev" in
    --target)
      COMPREPLY=($(compgen -W "$_oskel_targets" -- "$cur"))
      return
      ;;
    --mode)
      COMPREPLY=($(compgen -W "freestanding hosted" -- "$cur"))
      return
      ;;
    --linker)
      COMPREPLY=($(compgen -W "host own" -- "$cur"))
      return
      ;;
    --subsystem)
      COMPREPLY=($(compgen -W "console windows" -- "$cur"))
      return
      ;;
    -o|--output|--emit-header|--deps-file|--link-object)
      COMPREPLY=($(compgen -f -- "$cur"))
      return
      ;;
    -L|--library-path)
      COMPREPLY=($(compgen -d -- "$cur"))
      return
      ;;
    --link-lib)
      return
      ;;
    -e|--eval)
      return
      ;;
  esac

  if [ "$COMP_CWORD" -eq 1 ]; then
    COMPREPLY=($(compgen -W "$_oskel_commands -h --help -v --version -e --eval -c --check --json --no-jit --strict-types --loose-types --list-tests --docs-json --annotations-json" -- "$cur"))
    return
  fi

  local options="-h --help -v --version"
  if [ "$command" = "build" ]; then
    options="$options --target --mode --no-source-positions --source-table --source-snippet --inline-source-positions --link-lib -L --library-path --link-object --subsystem --linker --emit-object --emit-shared --emit-header --deps-file --static-ui -o --output"
  elif [ "$command" = "fmt" ]; then
    options="$options --check"
  else
    options="$options --json --no-jit --strict-types --loose-types -o --output"
  fi

  if [[ "$cur" == -* ]]; then
    COMPREPLY=($(compgen -W "$options" -- "$cur"))
  else
    COMPREPLY=($(compgen -f -X '!*.oskl' -- "$cur") $(compgen -d -- "$cur"))
  fi
}

complete -o default -F _oskel oskel
