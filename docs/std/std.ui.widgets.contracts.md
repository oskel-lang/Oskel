# std.ui.widgets.contracts

Widget contracts for `std.ui`.

An interface is compile-time metadata: a widget names it in `implements`
and the compiler checks the method surface, but it emits no runtime table
entry. The contracts live in their own module so a widget class module can
implement one without importing the facade.

## Interfaces

### `Widget`

**Methods**

#### `measure(maxWidth: int, measure: function): array`

#### `place(x: int, y: int, w: int, h: int, measure: function)`

#### `collect(out: array)`

#### `hitTest(x: int, y: int)`

#### `setHover(x: int, y: int): bool`

#### `setPressed(x: int, y: int): bool`

#### `clearPressed(): bool`

### `Interactive`

**Methods**

#### `activate(): bool`

