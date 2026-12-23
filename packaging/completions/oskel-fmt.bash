# bash completion for oskel-fmt

_oskel_fmt() {
  local cur
  cur="${COMP_WORDS[COMP_CWORD]}"
  COMPREPLY=()

  if [[ "$cur" == -* ]]; then
    COMPREPLY=($(compgen -W "-w --write --check -h --help --version -" -- "$cur"))
    return
  fi

  if [ "$COMP_CWORD" -eq 1 ] && [ "$cur" = "-" ]; then
    return
  fi

  COMPREPLY=($(compgen -f -X '!*.oskl' -- "$cur") $(compgen -d -- "$cur"))
}

complete -o default -F _oskel_fmt oskel-fmt
