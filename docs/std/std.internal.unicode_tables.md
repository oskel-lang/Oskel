# std.internal.unicode_tables

## Functions

### `graphemeValue(codePoint: int): int`

The UAX #29 break class plus the Extended_Pictographic and InCB flags.

### `propertyFlags(codePoint: int): int`

The `Cased`, `Case_Ignorable` and `Soft_Dotted` flags of `codePoint`.

### `combiningClass(codePoint: int): int`

The canonical combining class of `codePoint` (0 for every starter).

### `fullUpper(codePoint: int): array?`

The full uppercase expansion of `codePoint`, or `nil` when there is none.

### `fullLower(codePoint: int): array?`

The full lowercase expansion of `codePoint`, or `nil` when there is none.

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

### `LOCALE_LOWER`

let

### `LOCALE_UPPER`

let

