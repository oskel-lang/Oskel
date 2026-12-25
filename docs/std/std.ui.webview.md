# std.ui.webview

Namespace facade for the web view widget.

`import std.ui.webview as webview;` binds `webview.WebView`, and
`import std.ui.webview.WebView;` binds the class itself. The class lives in
its own module, so this file only re-exports it, exactly like `std.io`.

The widget is deliberately outside `std.ui` and `std.ui.widgets`: it is not
a control the tree activates, it is a hole the host fills with an engine,
and a program that wants one says so by importing it.

## Constants and variables

### `WebView`

let

