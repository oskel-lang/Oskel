# std.template

Standard library: text templates.

Imported as `import std.template;` (qualified: `std.template.render`),
`import std.template.*;` (unqualified: `render`), `import std.template as t;`
or `import { render, escapeHtml } from std.template;`.

A template is ordinary text with tags. The data is a map, and a tag reads a
dotted path from it:

  render("Hello, {{name}}!", {name: "Ada"})          // "Hello, Ada!"
  render("{{user.name}}", {user: {name: "Ada"}})     // "Ada"

A missing path and `nil` render as the empty text. A section treats `false`
and an empty string, array or map as absent. Every other value renders with
`str`.

Sections:

  {{#if path}} ... {{else}} ... {{/if}}        render when the path is present
  {{#unless path}} ... {{/unless}}             render when it is absent
  {{^path}} ... {{/path}}                     the short form of `#unless`
  {{#each path}} ... {{else}} ... {{/each}}    iterate an array or a map
  {{#with path}} ... {{/with}}                 render with the path as context

Inside `#each` the current value is `{{this}}`, its position is `{}`
(0-based), and `{}`/`{}` are bools. Iterating a map also
exposes `{}`. A dotted path is resolved against the current value first
and then against the enclosing contexts, so `{{name}}` works both at the top
level and inside an item that carries its own `name`.

A tag may carry filters after a pipe:

  render("{{name | upper}}", {name: "ada"})       // "ADA"
  render("{{text | html}}", {text: "<b>"})        // "&lt;b&gt;"

The filters are `upper`, `lower`, `trim`, `html` and `len` (the length of the
underlying value for a string, array or map). They are applied left to right.

`{{! comment }}` is removed, `{{{path}}}` and `{{&path}}` are the raw forms
(the same as `{{path}}`), and `{{` / `}}` are only special when they form a
tag.

A malformed template is a runtime error whose message is
`std.template: line N, column M: reason`; `tryRender` reports the same text
without aborting. `escapeHtml` is exported for a caller that builds markup
without the `html` filter.

The module is plain Oskel over maps, arrays, strings and closures, so it
behaves identically on the development VM, under `oskel build` and on
WebAssembly.

## Functions

### `escapeHtml(text: string): string`

Escapes `&`, `<`, `>`, `"` and `'` for HTML text.

### `render(template: any, data: any): string`

Renders `template` with `data`; a malformed template raises.

### `tryRender(template: any, data: any): map`

Returns `{ok, value, error}` instead of raising on a bad template.

