# std.cli

Standard library: command-line argument parsing.

Imported as `import std.cli;` (qualified: `std.cli.parse`),
`import std.cli.*;` (unqualified: `parse`), `import std.cli as cli;` or
`import { parse, usage } from std.cli;`.

A specification is a map:

  let spec = {
    name: "mytool",
    description: "Does things.",
    options: [
      {name: "verbose", short: "v", kind: "flag", help: "..."},
      {name: "output", short: "o", kind: "string", def: "out.txt"},
      {name: "count", short: "n", kind: "int", def: 1},
      {name: "tag", kind: "list"},
    ],
    positionals: [
      {name: "input", required: true},
      {name: "rest", variadic: true},
    ],
  };
  let result = parse(args(), spec);

`result` is `{ok, options, positionals, errors, help}`. `options` is a map
keyed by `name`, `positionals` is an array in declaration order (a variadic
positional is an array), `errors` is an array of messages and `ok` is true
when it is empty. `parse` never exits or prints: the caller decides what to
do with `errors` and `help`, and `usage(spec)` returns the help text.

Long options accept `--name value` and `--name=value`; short options accept
`-n value`, `-n=value`, `-n5` and a cluster of flags (`-vv`), and a value
option ends the cluster (`-vn5` is `-v -n 5`). `--` ends option parsing, a
bare `-` is a positional, and the last occurrence of a value option wins
unless its kind is `list`.

The module is plain Oskel over arrays, maps, strings and closures, so it
behaves identically on the development VM, under `oskel build` and on
WebAssembly.

## Functions

### `parse(arguments: any, spec: any): map`

Parses the argument vector against `spec` and returns the options, positionals and help flag.

### `usage(spec: any): string`

Renders the help text of `spec`.

