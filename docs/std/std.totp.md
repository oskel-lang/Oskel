# std.totp

One-time passwords: HOTP (RFC 4226) and TOTP (RFC 6238) over the HMAC
algorithms of std.hash.

`hotp` is the counter-based primitive: a code is `HMAC(key, counter)` with
the RFC 4226 dynamic truncation, rendered as `digits` decimal characters.
`totp` is the same primitive with the counter derived from the clock, which
is what an authenticator app shows: `counter = (now - t0) / period`.

The two rules a verifier gets wrong, and this module does not:

- **The secret is a key, not a password.** It is decoded from base32 (the
  form an authenticator app is given) or taken as bytes, and it is never
  stretched: a one-time-password secret is 160 bits of entropy from the
  server, not a human choice.
- **A code is compared in constant time and accepted only inside a window.**
  `verifyTotp` compares with std.hash.constantTimeEqual and asks for
  the codes `window` steps before and after the current one, because a phone
  clock drifts. A window of `1` (the default) accepts the previous, the
  current and the next code; widen it only as far as the drift requires,
  since every extra step is another code an attacker may guess.

The module is pure Oskel over std.encoding.base32Decode,
std.hash.hmacSha1 and string arithmetic, so the VM, a compiled image
and WebAssembly agree by construction.

```
let secret = "JBSWY3DPEHPK3PXP";           // base32, as an app receives it
let code = totp(secret);                    // the code for this instant
verifyTotp(secret, code);                   // true
uri(secret, {"issuer": "ACME", "account": "alice@acme.test"});
// otpauth://totp/ACME:alice%40acme.test?secret=JBSWY3DPEHPK3PXP&...
```

## Functions

### `counterAt(seconds: int, rest...: any): int`

The counter `seconds` falls in: `(seconds - t0) / period`, floored at 0.

### `hotp(secret: any, counter: int, rest...: any): string`

The HOTP code of `counter` for `secret` (base32 text or bytes).

`options` accepts `digits` (6..8, default 6) and `algorithm` (`SHA1`,
`SHA256` or `SHA512`, default `SHA1`).

### `totp(secret: any, rest...: any): string`

The TOTP code of the instant `at` (default: now) for `secret`.

`options` accepts `digits`, `algorithm`, `period` (seconds, default 30),
`t0` (the epoch the period grid starts at, default 0) and `at` (the instant,
default `time()`).

### `verifyHotp(secret: any, code: any, counter: int, rest...: any): bool`

True when `code` is the HOTP code of `counter` for `secret`.

The comparison is constant time, so a wrong code leaks neither its position
nor how many digits matched.

### `verifyTotp(secret: any, code: any, rest...: any): bool`

True when `code` is the TOTP code of `at` (default: now), `window` steps
either side of it for `secret`.

A phone clock drifts, so the default window of `1` accepts the code of the
previous, the current and the next period. Each extra step is another code an
attacker may guess, so keep the window as small as the drift requires.

### `uri(secret: any, rest...: any): string`

The `otpauth://totp/...` URI an authenticator app reads, per the Key URI
Format: `issuer` and `account` label the entry, and `secret`, `algorithm`,
`digits` and `period` describe the code.

`options` must carry `issuer` and `account`; it accepts `digits`,
`algorithm` and `period`. `t0` is refused, because the URI has no field that
carries it and an app would then compute a different code.

