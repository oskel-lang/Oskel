# std.ui.theme

Design tokens for `std.ui`.

A `Theme` is a plain value object: a palette, a radius scale, a spacing
scale and a type scale. `ui.applyTheme(root, theme)` copies the palette onto
a widget tree, and the radii give every surface the same corner treatment.
It is deliberately not a new runtime type: the widgets keep their own
fields, so a program that never calls `applyTheme` paints exactly what it
painted before.

  import std.ui as ui;
  import std.ui.theme as theme;

  let t = theme.dark();
  let root = ui.Window("Demo", 320, 200,
    ui.Column(8, [ui.Text("Hello", 24), ui.Button("OK", () => nil)]));
  ui.applyTheme(root, t);

A widget's explicit style wins: `applyTheme` replaces a field only while it
still holds the widget's built-in default, so `.withColor()` and
`.withStyle()` survive a theme.

## Classes

### `Theme`

**Fields**

- `dark: bool`
- `background: int`
- `surface: int`
- `surfaceAlt: int`
- `border: int`
- `text: int`
- `muted: int`
- `accent: int`
- `accentHover: int`
- `accentPressed: int`
- `accentSoft: int`
- `onAccent: int`
- `danger: int`
- `dangerSoft: int`
- `success: int`
- `successSoft: int`
- `warning: int`
- `warningSoft: int`
- `disabledBackground: int`
- `disabledText: int`
- `radiusSmall: int`
- `radiusMedium: int`
- `radiusLarge: int`
- `radiusPill: int`
- `spacingSmall: int`
- `spacingMedium: int`
- `spacingLarge: int`
- `fontSmall: int`
- `fontBody: int`
- `fontTitle: int`
- `fontHeading: int`

**Methods**

#### `init(darkMode: bool)`

Creates the widget.

#### `withAccent(color: int)`

Returns the widget with `color` accent colour.

#### `withRadii(small: int, medium: int, large: int)`

Returns the widget with `radii` set.

#### `withSpacing(small: int, medium: int, large: int)`

Returns the widget with `spacing` set.

#### `withFonts(small: int, body: int, title: int, heading: int)`

Returns the text with its four font sizes set.

## Functions

### `light(): Theme`

### `dark(): Theme`

