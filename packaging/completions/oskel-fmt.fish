# fish completion for oskel-fmt

complete -c oskel-fmt -f
complete -c oskel-fmt -s h -l help -d 'Print this help and stop'
complete -c oskel-fmt -l version -d 'Print the version and stop'
complete -c oskel-fmt -s w -l write -d 'Rewrite the files in place'
complete -c oskel-fmt -l check -d 'Report the files that would change'
complete -c oskel-fmt -a '(__fish_complete_path)'
