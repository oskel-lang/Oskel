# std.ui.widgets.Event

`std.ui.widgets.Event` is a class module: one file, one public class.

## Classes

### `Event`

A routed UI event. `kind` is `pointerdown`, `pointerup`, `pointermove`,
`click` or `wheel`; `target` is the deepest widget under the pointer and
`currentTarget` is the widget whose handler is running. A handler calls
`stopPropagation()` to end the walk, or `preventDefault()` to mark the event
as handled without stopping the walk.

**Fields**

- `kind: string`
- `x: int`
- `y: int`
- `delta: int`
- `key: string`
- `ctrl: bool`
- `shift: bool`
- `alt: bool`
- `target: any`
- `currentTarget: any`
- `phase: string`
- `bubbles: bool`
- `handled: bool`
- `defaultPrevented: bool`
- `propagationStopped: bool`

**Methods**

#### `init(kind: string, x: int, y: int, bubbles: bool)`

Creates the event.

#### `stopPropagation()`

Stops the capture/bubble walk.

#### `preventDefault()`

Marks the event as handled without stopping the walk.

