# bash completion for oskelp
#
# Static on purpose: `oskelp` is an Oskel program, so a completion that ran the
# tool on every Tab would pay a VM start. The lists below follow `oskelp --help`;
# keep them in step when a command or an option is added.

_oskelp_commands="new init add remove package pkg publish yank update outdated search info build run check test bench annotations metadata fmt clean tree"
_oskelp_targets="x86_64-linux-sysv linux-x64 x86_64-windows-win64 windows-x64 x86_64-macos-sysv macos-x64 aarch64-macos-aapcs64 macos-arm64 x86_64-freestanding-sysv baremetal-x64 wasm32-freestanding-wasm wasm32"

_oskelp() {
  local cur prev command
  cur="${COMP_WORDS[COMP_CWORD]}"
  prev="${COMP_WORDS[COMP_CWORD - 1]}"
  command="${COMP_WORDS[1]}"
  COMPREPLY=()

  case "$prev" in
    --target)
      COMPREPLY=($(compgen -W "$_oskelp_targets" -- "$cur"))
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
    --vcs)
      COMPREPLY=($(compgen -W "none git" -- "$cur"))
      return
      ;;
    --manifest-path|--output|--emit-header|--registry)
      COMPREPLY=($(compgen -f -- "$cur"))
      return
      ;;
    --package|-p)
      COMPREPLY=($(compgen -d -- "$cur"))
      return
      ;;
    --version|--precise|--iterations|--path|--name|--git|--rev|--tag|--branch)
      return
      ;;
  esac

  if [ "$COMP_CWORD" -eq 1 ]; then
    COMPREPLY=($(compgen -W "$_oskelp_commands -h --help -v --version" -- "$cur"))
    return
  fi

  local options="-h --help"
  case "$command" in
    new|init)
      options="$options --name --vcs"
      ;;
    add)
      options="$options --version --path --git --rev --tag --branch --package -p --manifest-path"
      ;;
    remove)
      options="$options --package -p --manifest-path"
      ;;
    package|pkg)
      options="$options --output --package -p --manifest-path"
      ;;
    publish)
      options="$options --registry --package -p --manifest-path"
      ;;
    yank)
      options="$options --version --undo --registry"
      ;;
    update)
      options="$options --precise --manifest-path"
      ;;
    outdated|search|info)
      options="$options --manifest-path"
      ;;
    build)
      options="$options --target --mode --linker --emit-object --emit-shared --emit-header --verbose --locked --package -p --manifest-path"
      ;;
    run)
      options="$options --native --target --mode --linker --verbose --locked --package -p --manifest-path"
      ;;
    check)
      options="$options --locked --package -p --manifest-path"
      ;;
    test|bench)
      options="$options --native --target --mode --linker --verbose --iterations --locked --package -p --manifest-path"
      ;;
    annotations)
      options="$options --package -p --output --manifest-path"
      ;;
    metadata)
      options="$options --no-deps --format-version --locked --package -p --manifest-path"
      ;;
    fmt)
      options="$options --check --package -p --manifest-path"
      ;;
    clean|tree)
      options="$options --package -p --manifest-path"
      ;;
  esac

  if [[ "$cur" == -* ]]; then
    COMPREPLY=($(compgen -W "$options" -- "$cur"))
  else
    COMPREPLY=($(compgen -f -- "$cur"))
  fi
}

complete -o default -F _oskelp oskelp
