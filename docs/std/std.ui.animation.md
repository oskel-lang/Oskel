# std.ui.animation

Animation primitives for `std.ui`.

`Tween` maps a time interval to a value with an easing curve. It is pure
state: `tickAt(now)` advances it from a caller-supplied clock, so a headless
test is deterministic and the native window loop and the browser bridge can
share the same code. `Animated` is the widget wrapper that applies a tween's
current value to a callback and forwards layout, painting and pointer state
to its child.

  import std.ui as ui;
  import std.ui.animation as animation;

  let bar = ui.ProgressBar(0, 100);
  let tween = animation.Tween(0.0, 100.0, 600)
    .withEasing(animation.Easing.EASE_OUT);
  let animated = animation.Animated(bar, tween,
    (value: double) => { _ = bar.setValue(int(value + 0.5)); });
  animated.start();

The window loop calls `ui.tickAnimations(root)`, which advances an
`Animated` wrapper and then its child. A tween does not allocate per frame;
its fields are the whole state.

## Classes

### `Tween`

A value that moves from `fromValue` to `toValue` over `durationMs`.
`startAt`/`start` begin the clock, `tickAt`/`tick` advance it, and `value`
reports the current eased value. A delay postpones the first movement; a
loop repeats the interval; `alternate` reverses every other loop.

**Fields**

- `fromValue: double`
- `toValue: double`
- `durationMs: int`
- `delayMs: int`
- `easing: Easing`
- `loop: bool`
- `alternate: bool`
- `startedAt: double`
- `current: double`
- `displayProgress: double`
- `active: bool`
- `completed: bool`

**Methods**

#### `init(fromValue: double, toValue: double, durationMs: int)`

Creates the widget.

#### `withDuration(durationMs: int)`

Returns the animation with `durationMs`.

#### `withDelay(delayMs: int)`

Returns the animation with `delayMs`.

#### `withEasing(easing: Easing)`

Returns the animation with `easing`.

#### `withLoop(loop: bool)`

Returns the widget looping or not.

#### `withAlternate(alternate: bool)`

Returns the list alternating row colours.

#### `startAt(now: double)`

Starts the animation at `now`.

#### `start()`

Starts the animation.

#### `stop()`

Stops the animation.

#### `reset()`

Resets the widget to its initial state.

#### `tickAt(now: double): bool`

Advances the animation to `now`; true when another frame is needed.

#### `tick(): bool`

Advances the widget's animation; true when another frame is needed.

#### `value(): double`

Returns the value.

#### `progress(): double`

Returns the animation progress, 0 through 1.

#### `easedProgress(): double`

Returns the eased animation progress, 0 through 1.

#### `isRunning(): bool`

True while the animation runs.

#### `isFinished(): bool`

True when the animation finished.

### `Animated`

A transparent widget wrapper that advances a tween and applies its value to
`onValue`. Layout, painting, hit testing and pointer state belong to the
child, so wrapping a widget does not change how it measures or paints.

**Fields**

- `x: int`
- `y: int`
- `w: int`
- `h: int`
- `id: string`
- `hover: bool`
- `pressed: bool`
- `focus: bool`
- `disabled: bool`
- `accessibilityRole: string`
- `cursorKind: string`
- `hoverT: double`
- `rowPrev: int`
- `rowTracked: int`
- `rowT: double`
- `rowAt: double`
- `pressT: double`
- `transitionMs: int`
- `opacity: double`
- `accessibilityLabel: string`
- `flexGrow: int`
- `flexShrink: int`
- `flexBasis: int`
- `viewX: int`
- `viewY: int`
- `viewW: int`
- `viewH: int`
- `radius: int`
- `zIndex: int`
- `listeners: map`
- `visibleY: int`
- `visibleH: int`
- `child: any`
- `tween: Tween`
- `onValue: function`

**Methods**

#### `init(child: any, tween: Tween, onValue: function)`

Creates the widget.

#### `withViewport(x: int, y: int, w: int, h: int)`

Returns the component with the rectangle a floating child must stay inside.

#### `withCursor(kind: string)`

Returns the component with an explicit pointer cursor kind.

#### `withAccessibility(role: string, label: string)`

Returns the component with an accessibility role and label.

#### `withDisabled(enabled: bool)`

Returns the widget with its `disabled` flag set from `enabled`.

#### `withOpacity(value: double)`

Returns the widget painting its subtree at `value` opacity (0..1).

#### `withFlex(grow: int, shrink: int, basis: int)`

Returns the component with its flex grow, shrink and basis factors set.

#### `withId(id: string)`

Returns the component with `id` as its stable identifier.

#### `withRadius(radius: int)`

Returns the component with `radius` pixels of corner rounding.

#### `withZIndex(index: int)`

Returns the component with its sibling paint order set.

#### `on(kind: string, handler: function)`

Returns the component with `handler` added for `kind`.

#### `off(kind: string, handler: function)`

Returns the component with `handler` removed from `kind`.

#### `emit(event: any): bool`

Runs this component's handlers for `event`; true when one ran.

#### `withVisibleRange(y: int, h: int)`

Returns the component with the visible range of its clipping ancestor.

#### `contains(x: int, y: int): bool`

True when `x, y` lies inside the component's frame.

#### `measure(maxWidth: int, measure: function): array`

Measures the widget within `maxWidth` using `measure` for text.

#### `place(x: int, y: int, w: int, h: int, measure: function)`

Places the widget at `x, y` with size `w, h`.

#### `collect(out: array)`

Appends the widget's display-list commands to `out`.

#### `cursorAt(x: int, y: int): string`

Returns the pointer kind for `x, y`, or an empty string to inherit one.

#### `hitTest(x: int, y: int)`

Returns the deepest interactive widget at `x, y`, or `nil`.

#### `setHover(x: int, y: int): bool`

Updates the hover state for `x, y`; true when it changed.

#### `setPressed(x: int, y: int): bool`

Updates the pressed state for `x, y`; true when it changed.

#### `clearPressed(): bool`

Clears the pressed state; true when it was set.

#### `tickTransition(): bool`

Advances the hover and press fades; true while one is in flight.

#### `startAt(now: double)`

Starts the animation at `now`.

#### `start()`

Starts the animation.

#### `stop()`

Stops the animation.

#### `reset()`

Resets the widget to its initial state.

#### `tickAt(now: double): bool`

Advances the animation to `now`; true when another frame is needed.

#### `tick(): bool`

Advances the widget's animation; true when another frame is needed.

## Enums

### `Easing`

**Members**

- `LINEAR`
- `EASE_IN` = 1
- `EASE_OUT` = 2
- `EASE_IN_OUT` = 3
- `EASE_IN_CUBIC` = 4
- `EASE_OUT_CUBIC` = 5
- `EASE_IN_OUT_CUBIC` = 6
- `BACK_OUT` = 7

## Functions

### `clamp01(value: double): double`

### `lerp(fromValue: double, toValue: double, progress: double): double`

### `lerpInt(fromValue: int, toValue: int, progress: double): int`

### `ease(kind: Easing, progress: double): double`

