# std.internal.unicode_tables

## Functions

### `graphemeValue(codePoint: int): int`

The UAX #29 break class plus the Extended_Pictographic and InCB flags.

### `wordValue(codePoint: int): int`

The UAX #29 Word_Break class of `codePoint`.

### `propertyFlags(codePoint: int): int`

The `Cased`, `Case_Ignorable` and `Soft_Dotted` flags of `codePoint`.

### `combiningClass(codePoint: int): int`

The canonical combining class of `codePoint` (0 for every starter).

### `fullUpper(codePoint: int): array?`

The full uppercase expansion of `codePoint`, or `nil` when there is none.

### `fullLower(codePoint: int): array?`

The full lowercase expansion of `codePoint`, or `nil` when there is none.

### `fullTitle(codePoint: int): array?`

The full titlecase expansion of `codePoint`, or `nil` when there is none.

## Constants and variables

### `UNICODE_VERSION`

const

### `GCB_OTHER`

const

### `GCB_CR`

const

### `GCB_LF`

const

### `GCB_CONTROL`

const

### `GCB_EXTEND`

const

### `GCB_ZWJ`

const

### `GCB_REGIONAL_INDICATOR`

const

### `GCB_PREPEND`

const

### `GCB_SPACING_MARK`

const

### `GCB_L`

const

### `GCB_V`

const

### `GCB_T`

const

### `GCB_LV`

const

### `GCB_LVT`

const

### `GRAPHEME_EXTENDED_PICTOGRAPHIC`

const

### `GRAPHEME_INCB_CONSONANT`

const

### `GRAPHEME_INCB_LINKER`

const

### `GRAPHEME_INCB_EXTEND`

const

### `WORD_ALETTER`

const

### `WORD_CR`

const

### `WORD_DOUBLE_QUOTE`

const

### `WORD_EXTEND`

const

### `WORD_EXTENDNUMLET`

const

### `WORD_FORMAT`

const

### `WORD_HEBREW_LETTER`

const

### `WORD_KATAKANA`

const

### `WORD_LF`

const

### `WORD_MIDLETTER`

const

### `WORD_MIDNUM`

const

### `WORD_MIDNUMLET`

const

### `WORD_NEWLINE`

const

### `WORD_NUMERIC`

const

### `WORD_OTHER`

const

### `WORD_REGIONAL_INDICATOR`

const

### `WORD_SINGLE_QUOTE`

const

### `WORD_WSEGSPACE`

const

### `WORD_ZWJ`

const

### `PROPERTY_CASED`

const

### `PROPERTY_CASE_IGNORABLE`

const

### `PROPERTY_SOFT_DOTTED`

const

### `GRAPHEME_FIRST`

let

### `GRAPHEME_VALUE`

let

### `WORD_FIRST`

let

### `WORD_VALUE`

let

### `PROPERTY_FIRST`

let

### `PROPERTY_VALUE`

let

### `COMBINING_FIRST`

let

### `COMBINING_VALUE`

let

### `FULL_UPPER`

let

### `FULL_LOWER`

let

### `FULL_TITLE`

let

### `LOCALE_LOWER`

let

### `LOCALE_UPPER`

let

