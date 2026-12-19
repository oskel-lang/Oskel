# std.net

Standard library: network addresses and host/port text.

Imported as `import std.net;` (qualified: `std.net.parseIPv4`),
`import std.net.*;` (unqualified: `parseIPv4`), `import std.net as net;` or
`import { parseIPv4, splitHostPort } from std.net;`.

This is the *text* half of networking: parsing and formatting IPv4 and IPv6
addresses, CIDR prefixes and `host:port` pairs. It opens no socket and does
no DNS lookup. The socket binding is `std.internal.net`, a hosted POSIX TCP
layer over `extern "C"` (BACKLOG §6 item 40); keeping this module pure is
what lets it behave the same on the VM, under `oskel build` and in a `.wasm`
module.

An IPv4 address is an `int` in `0..4294967295` -- the dotted quad read as one
32-bit number -- and an IPv6 address is an array of eight `int` groups in
`0..65535`. No new runtime type is introduced, so an address compares,
nests in a collection and prints with `str` like any other value.

The module is pure Oskel over the portable primitive surface (indexing,
slicing, `len`, `ord`/`chr`, `str`, `type`, `panic`, `for ... in`,
closures, the arithmetic and bitwise operators), so it runs identically on
the development VM, under `oskel build` and on WebAssembly.

Textual rules, all deliberate:
  - `parseIPv4` rejects a leading zero (`010` is not 8): an address is
    written in decimal without padding, and accepting `010` would make
    `parseIPv4` disagree with `int("010")`.
  - `formatIPv6` prints the RFC 5952 form: lowercase, no leading zeros, and
    the longest run of zero groups (two or more, leftmost on a tie) replaced
    by `::`. An IPv4-mapped address prints in hex groups (`::ffff:c000:201`),
    which is the same address; `parseIPv6` accepts both spellings.
  - `splitHostPort` needs brackets around an IPv6 host with a port. A bare
    address with more than one colon is the host itself, never a host and a
    port, because the split would be ambiguous.

## Functions

### `isIPv4(text: any): bool`

True when `text` is a dotted-quad IPv4 address.

### `parseIPv4(text: any): int`

Parses a dotted-quad address into an `int` in host order.

### `formatIPv4(value: int): string`

Formats an IPv4 `int` as a dotted quad.

### `isIPv6(text: any): bool`

True when `text` is an IPv6 address.

### `parseIPv6(text: any): array`

Parses an IPv6 address into eight 16-bit groups.

### `formatIPv6(groups: array): string`

Formats eight 16-bit groups as an IPv6 address, with `::` compression.

### `isIP(text: any): bool`

True when `text` is an IPv4 or IPv6 address.

### `splitHostPort(text: any): map`

Splits `host:port`, `[v6]:port` or a bare host into `{host, port}`.

### `joinHostPort(host: string, port: any): string`

Joins a host and a port, bracketing an IPv6 host.

### `normalizeHost(text: any): string`

Lower-cases a host and strips the brackets of an IPv6 literal.

### `prefixToMask(prefix: int): int`

Returns the IPv4 netmask of a prefix length.

### `maskToPrefix(mask: any): int`

Returns the prefix length of an IPv4 netmask, or `-1` when it is not contiguous.

### `networkOf(address: int, prefix: int): int`

Returns the network address of `address` under `prefix`.

### `broadcastOf(address: int, prefix: int): int`

Returns the broadcast address of `address` under `prefix`.

### `addressCount(prefix: int): int`

Returns how many addresses the prefix covers.

### `hostCount(prefix: int): int`

Returns how many of those addresses are usable hosts.

### `parseCIDR(text: any): map`

Parses `a.b.c.d/n` into `{address, prefix, network, broadcast}`.

### `contains(network: int, prefix: int, address: int): bool`

True when `address` is inside the network.

### `isLoopback(address: int): bool`

True for `127.0.0.0/8`.

### `isUnspecified(address: int): bool`

True for `0.0.0.0`.

### `isPrivate(address: int): bool`

True for an RFC 1918 address.

### `isLinkLocal(address: int): bool`

True for `169.254.0.0/16`.

### `isMulticast(address: int): bool`

True for `224.0.0.0/4`.

### `defaultPort(scheme: any): any`

Returns the default port of a scheme (`http`, `https`, `ssh`, ...), or `nil`.

