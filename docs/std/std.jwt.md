# std.jwt

JSON Web Tokens (RFC 7519) over the HMAC algorithms of std.hash:
`HS256`, `HS384` and `HS512`.

The module is small on purpose. It signs a claim map, verifies a token and
answers the claims -- and it does the three things an HMAC JWT has to do
right, because the rest of the world gets them wrong:

- **The verifier is told the algorithm; the token never chooses it.** A
  service that reads `alg` from the untrusted header is the algorithm
  confusion attack (`alg: none`, or HS256 verified with a public RSA key as
  the secret), so `tryVerify` takes the algorithm as an argument, compares it
  against the header and refuses any mismatch by name.
- **`alg: none` is refused** with its own message rather than as "unsupported".
- **The signature is compared in time that does not depend on the match**,
  through std.hash.constantTimeEqual, so a tag cannot be guessed byte
  by byte from the response time.

The claim checks a token carries meaning through -- `exp`, `nbf`, `iat`, and
optionally `iss`/`aud` -- are applied here with a leeway, so a caller cannot
forget one and believe a token that expired in 2019. Nothing is decoded
without verification: there is no `claimsWithoutVerifying`, because that
function is how a service ends up trusting a forged token.

The module opens no socket and needs no host, so the VM, `oskel build` and
WebAssembly agree: `tests/192_std_jwt.oskl` is the VM fixture and
`tests/native_build_jwt.oskl` the three-engine parity fixture.

## Functions

### `sign(claims: map, secret: any, algorithm: string): string`

Signs `claims` and answers the compact token.

The header is `{"alg": algorithm, "typ": "JWT"}`, written in that order, and
the claims are serialized in the map's own order, so the same map under the
same secret always produces the same token.

The secret is whatever HMAC accepts -- a string (its UTF-8 bytes) or a byte
array. An HMAC secret is a **shared** secret: every service that can verify a
token can also mint one, which is why a public key must never be used here.

**Parameters**

- `claims` — the payload to sign; must be a map, as RFC 7519 requires
- `secret` — the shared secret (a string or a byte array)
- `algorithm` — `"HS256"`, `"HS384"` or `"HS512"`

**Returns** — the `header.payload.signature` token

**Since** 0.10.0

**See also**

- tryVerify, verify

**Example**

```oskl
import std.jwt;
let token = jwt.sign({"sub": "42", "exp": 4102444800}, sharedSecret, "HS512");
```

### `tryVerify(token: string, secret: any, algorithm: string, rest...: any): map`

Verifies `token` and answers `{ ok, claims, error }`.

Total: every failure -- a malformed token, a wrong algorithm, a forged
signature, an expired claim -- comes back as `ok == false` with an `error`
value, so a request handler needs no `pcall` and a hostile token cannot take
the process down.

The signature is checked **before** the payload is parsed, so a forged token
never reaches the JSON reader. `algorithm` is what this verifier accepts and
must match the header; a token that names another one is refused.

The claim checks are: `exp` (expired when `now > exp + leeway`), `nbf`
(refused while `now < nbf - leeway`), `iat` (refused while `now < iat -
leeway`), `requireExp`, `issuer` and `audience`. A claim of a type that is not
a number of seconds is an error, not a skip.

`options` (one optional map) takes `leeway` (seconds, default 0), `now`
(defaults to the wall clock, for a test), `requireExp` (default `false`),
`issuer` and `audience`. An unknown key is an error, so a typo cannot quietly
turn a check off.

**Parameters**

- `token` — the compact token
- `secret` — the shared secret the token was signed with
- `algorithm` — the algorithm this verifier accepts
- `rest` — the optional option map (its keys are the ones described above)

**Returns** — `{ ok: true, claims, error: nil }` or `{ ok: false, claims: nil, error }`

**Since** 0.10.0

**See also**

- verify, sign

**Example**

```oskl
let result = jwt.tryVerify(token, sharedSecret, "HS512", {"leeway": 60});
if (result.ok) {
print(result.claims["sub"]);
}
```

### `verify(token: string, secret: any, algorithm: string, rest...: any): map`

The claims of a verified token, or a raised error.

The raising form of tryVerify, for a caller that treats a bad token
as a bug rather than a request it must answer. Prefer `tryVerify` on the
request path.

**Parameters**

- `token` — the compact token
- `secret` — the shared secret the token was signed with
- `algorithm` — the algorithm this verifier accepts
- `rest` — the optional option map (its keys are the ones described above)

**Returns** — the verified claims

**Since** 0.10.0

**See also**

- tryVerify, sign

