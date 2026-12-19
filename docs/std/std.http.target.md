# std.http.target

Standard library: the request-target forms of RFC 9112 §3.2.

`std.http.Request` and `std.http.message` both have to turn the text a caller
gives them into the target of a request line plus the authority the message
connects to. That decision lives here once, so the builder raises the same
error text the parser reports as a value.

The four forms:

  absolute-form   "https://example.com/a?b"  -> target "/a?b", host, port
  origin-form     "/a?b"                    -> target "/a?b"
  asterisk-form   "*"                       -> target "*"
  authority-form  "example.com:443"         -> target "example.com:443", host, port

This is plain Oskel over strings, `std.url` and `std.net`, so the VM,
`oskel build` and WebAssembly agree.

## Functions

### `classify(url: any): map`

Classifies a request target as origin, absolute, authority or asterisk.

