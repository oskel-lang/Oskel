#pragma once

#include <cstdint>

// The contract of `randomBytes(n)`, the language's one CSPRNG surface.
//
// The builtin answers `n` bytes as an array of integers in `0..255` -- the same
// shape `std.hash` takes as input and answers as a digest -- and every engine
// must agree on the cap and on the wording, because `pcall` makes the failure
// observable (a negative count and a count above the cap are runtime errors, not
// compile-time ones: the count is a value).
//
// `kMaxRandomBytes` is deliberately far above any key, salt, nonce or token a
// program needs (a 32-byte key, a 16-byte salt, a 1024-byte seed) and far below
// anything that would make the array a bulk buffer: a program that wants
// megabytes of bytes allocates a `buffer(n)` and fills it in chunks, which keeps
// one builtin call from building an array of millions of boxed values.
namespace native {

inline constexpr std::int64_t kMaxRandomBytes = 1 << 20;  // 1 MiB

}  // namespace native
