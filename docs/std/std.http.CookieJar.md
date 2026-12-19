# std.http.CookieJar

`std.http.CookieJar` is a class module: one file, one public class. The
PascalCase file name is what makes `import std.http.CookieJar;` bind the
class itself instead of the module table (docs/language.md §18.6).

A cookie jar for an HTTP client. It stores the cookies a response set and
answers the `Cookie` header a later request needs:

  let jar = CookieJar();
  jar.store("sid=abc; Path=/app; Secure; HttpOnly", "https://example.com/app/login");
  jar.headerFor("https://example.com/app/home")   // "sid=abc"

`store` parses one `Set-Cookie` field, derives the host-only flag and the
default path from the request URL, and replaces an existing cookie with the
same name, domain and path. `storeHeaders` reads every `Set-Cookie` in a
header list. `headerFor` filters by domain, path, `Secure` and expiry, and
orders longer paths first, as RFC 6265 asks.

There is no public-suffix list: a `Domain` that domain-matches the request
host is accepted. A caller that accepts cookies from untrusted hosts should
validate the domain before storing it. Expiry uses `time()` and the
`Expires`/`Max-Age` attributes; a `Max-Age` of zero or less removes the
matching cookie. The class is plain Oskel over arrays, maps and strings, so
the VM, `oskel build` and WebAssembly agree.

## Classes

### `CookieJar`

A cookie store for an HTTP client.

**Methods**

#### `init(): void`

Creates an empty jar.

#### `store(text: string, url: string): CookieJar`

Stores one `Set-Cookie` field for the request URL and returns the jar.

#### `storeHeaders(headers: array, url: string): CookieJar`

Stores every `Set-Cookie` in a header list and returns the jar.

#### `headerFor(url: string): string`

Returns the `Cookie` header for `url`, or `""` when no cookie matches.

#### `cookies(): array`

Returns a shallow copy of the stored cookies.

#### `clear(): CookieJar`

Empties the jar and returns it.

#### `size(): int`

Returns how many cookies the jar holds.

#### `isEmpty(): bool`

True when the jar holds no cookies.

