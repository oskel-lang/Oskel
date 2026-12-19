#include "unicode_space.h"

// Unicode 15.1.0 White_Space. Every entry is a closed interval; the table is
// the single source of truth the VM and the two native backends read.
const UnicodeSpaceRange kUnicodeSpaceRanges[] = {
    {0x0009, 0x000D},  // tab, line feed, vertical tab, form feed, carriage return
    {0x0020, 0x0020},  // space
    {0x0085, 0x0085},  // next line
    {0x00A0, 0x00A0},  // no-break space
    {0x1680, 0x1680},  // ogham space mark
    {0x2000, 0x200A},  // en quad .. hair space
    {0x2028, 0x2029},  // line separator, paragraph separator
    {0x202F, 0x202F},  // narrow no-break space
    {0x205F, 0x205F},  // medium mathematical space
    {0x3000, 0x3000},  // ideographic space
};
const std::size_t kUnicodeSpaceRangeCount =
    sizeof(kUnicodeSpaceRanges) / sizeof(kUnicodeSpaceRanges[0]);

bool isUnicodeSpace(uint32_t codePoint) {
  std::size_t low = 0;
  std::size_t high = kUnicodeSpaceRangeCount;
  while (low < high) {
    const std::size_t mid = low + (high - low) / 2;
    if (codePoint < kUnicodeSpaceRanges[mid].first) {
      high = mid;
    } else if (codePoint > kUnicodeSpaceRanges[mid].last) {
      low = mid + 1;
    } else {
      return true;
    }
  }
  return false;
}
