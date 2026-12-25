# std.ui.browser

Browser event bridge for a `std.ui` tree.

The module is pure Oskel: it turns the integer event codes a browser host
sends into the same `ui.pointer*`, `ui.wheel` and keyboard calls the native
window loop uses. An application exports a frame and an event function:

  import std.ui as ui;
  import std.ui.browser as browser;
  import std.json;

  var root = ui.Window(...);

  export fn oskelFrame(width: int, height: int): int {
    _ = browser.frame(root, width, height);
    return 0;
  }

  export fn oskelEvent(kind: int, a: int, b: int, c: int): int {
    _ = browser.dispatch(root, kind, a, b, c);
    return 0;
  }

`hosts/wasm/oskel_ui.mjs` calls those two exports. The event codes and
modifier bits are stable because both sides ship together.

`frame` prints three kinds of line: `@@frame <json>` with the display list,
`@@webviews <json>` with the visible rectangle and the content box of every
`WebView` (the host positions one clipped `<iframe>` per entry, because a
canvas cannot paint a page, and crops the page rather than resizing it), and
`@@ime <json>` with the focused field's caret area.

## Functions

### `frame(root: any, width: int, height: int): array`

### `dispatch(root: any, kind: int, a: int, b: int, c: int): bool`

## Constants and variables

### `EVENT_POINTER_MOVE`

const

### `EVENT_POINTER_DOWN`

const

### `EVENT_POINTER_UP`

const

### `EVENT_POINTER_LEAVE`

const

### `EVENT_WHEEL`

const

### `EVENT_KEY_DOWN`

const

### `EVENT_TEXT`

const

### `EVENT_RESIZE`

const

### `EVENT_CLOSE`

const

### `EVENT_TEXT_BEGIN`

const

### `EVENT_TEXT_CHAR`

const

### `EVENT_TEXT_END`

const

### `EVENT_COMPOSE_BEGIN`

const

### `EVENT_COMPOSE_CHAR`

const

### `EVENT_COMPOSE_END`

const

### `MOD_CTRL`

const

### `MOD_SHIFT`

const

### `MOD_ALT`

const

### `MOD_META`

const

### `KEY_BACKSPACE`

const

### `KEY_TAB`

const

### `KEY_ENTER`

const

### `KEY_ESCAPE`

const

### `KEY_SPACE`

const

### `KEY_PAGE_UP`

const

### `KEY_PAGE_DOWN`

const

### `KEY_END`

const

### `KEY_HOME`

const

### `KEY_LEFT`

const

### `KEY_UP`

const

### `KEY_RIGHT`

const

### `KEY_DOWN`

const

### `KEY_DELETE`

const

### `KEY_A`

const

### `KEY_C`

const

### `KEY_V`

const

### `KEY_X`

const

### `KEY_Y`

const

### `KEY_Z`

const

### `textBuffer`

var

### `compositionBuffer`

var

