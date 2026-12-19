#ifndef OSKEL_UNICODE_SPACE_H
#define OSKEL_UNICODE_SPACE_H

#include <cstddef>
#include <cstdint>

// The Unicode White_Space property (Unicode 15.1.0): the code points `trim`,
// `trimStart`, `trimEnd` and the no-separator `split()` treat as whitespace.
// The ranges are sorted and non-overlapping, which is what the binary search
// relies on; the AOT and WebAssembly backends emit the same table into their
// images instead of duplicating the set.
struct UnicodeSpaceRange {
  uint32_t first;
  uint32_t last;
};
extern const UnicodeSpaceRange kUnicodeSpaceRanges[];
extern const std::size_t kUnicodeSpaceRangeCount;

bool isUnicodeSpace(uint32_t codePoint);

#endif  // OSKEL_UNICODE_SPACE_H
