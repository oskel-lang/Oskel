# std.unicode

Standard library: Unicode text segmentation and case mapping.

Imported as `import std.unicode;` (qualified: `std.unicode.graphemes`),
`import std.unicode.*;` (unqualified: `graphemes`), `import std.unicode as
u;` or `import { graphemes, toUpper } from std.unicode;`.

The engine's string methods count code points. A user sees *grapheme
clusters*: `"e"` followed by a combining acute is one `é`, a flag is two
regional indicators, and a family emoji is several pictographs joined by
zero-width joiners. This module implements the default extended grapheme
cluster boundaries of UAX #29 (Unicode 15.1.0), including CR LF, Hangul
syllables, prepended concatenation marks, spacing marks, emoji ZWJ
sequences, emoji modifiers and the Indic conjunct rule (`GB9c`), so
`graphemes("👨‍👩‍👧‍👦")` is one element and `reverse` never splits a
cluster.

Case mapping has two gaps in the string methods. They apply the Unicode
*simple* mapping, so `"ß".upper()` is `"ß"` rather than `"SS"`, and they
have no locale. `toUpper`/`toLower` here apply the full mappings from
`SpecialCasing.txt` (a character may expand to several, and a Greek final
sigma is chosen from context), while `toUpperLocale`/`toLowerLocale` apply
the locale rules Unicode publishes for Turkish (`tr`), Azerbaijani (`az`)
and Lithuanian (`lt`):

```
toLowerLocale("DİYARBAKIR", "tr")   // "diyarbakır"
toUpperLocale("straße", "tr")       // "STRASSE"
toLowerLocale("I\u0300", "lt")      // "i̇̀" (dot above retained)
```

The locale is a BCP 47 tag; only its primary subtag is read
(`tr-TR`, `tr_TR` and `TR` all mean `tr`), and an unknown language falls
back to the root rules. The rules are the data Unicode publishes, not a
CLDR tailoring: Dutch `IJ`, Greek accent removal and locale-specific
titlecasing are outside this surface.

Word segmentation is the other UAX #29 algorithm: `wordSegments` is the
exact partition of the default word boundaries, `words` keeps the segments
that contain a letter, a digit, katakana or an ideographic underscore, and
`toTitle` titlecases the first cased character of each word with Unicode's
title mapping. `"o'neill"` is one word and `"ßeta"` becomes `"Sseta"`.
Dictionary-based segmentation (Thai, Lao, Khmer, Myanmar) is not
implemented: those scripts use the default rule, which separates every
character, and the module documents that rather than guessing.

Everything is written over the portable primitive surface (indexing,
`len`, `ord`/`chr`, `upper`/`lower`, arrays and closures), so the VM, an AOT
image and WebAssembly agree byte for byte. The properties and mappings come
from `std.internal.unicode_tables`, which `tools/gen_unicode_case`
regenerates from the Unicode Character Database.

## Functions

### `graphemes(text: string): array`

The extended grapheme clusters of `text`, in order.

```
graphemes("a\u0301b")        // ["a\u0301", "b"]
graphemes("🇺🇸🇨🇦")           // ["🇺🇸", "🇨🇦"]
graphemes("👨‍👩‍👧‍👦!")        // ["👨‍👩‍👧‍👦", "!"]
graphemes("")                // []
```

### `graphemeCount(text: string): int`

The number of extended grapheme clusters in `text`: the length a display
or a cursor would count, not `len`'s code-point count.

```
graphemeCount("a\u0301b")    // 2
graphemeCount("👨‍👩‍👧‍👦")      // 1
```

### `graphemeAt(text: string, index: int): string`

The grapheme cluster at `index` (zero-based).

Raises a runtime error when `index` is outside `0 .. graphemeCount - 1`.

```
graphemeAt("a\u0301b", 0)    // "a\u0301"
```

### `reverse(text: string): string`

`text` with its grapheme clusters in reverse order.

A combining mark stays with its base and an emoji sequence stays whole, so
the result is the visually reversed text, unlike `reversed()`, which
reverses code points.

```
reverse("a\u0301b")     // "ba\u0301"
reverse("👨‍👩‍👧‍👦!")      // "!👨‍👩‍👧‍👦"
```

### `wordSegments(text: string): array`

The default UAX #29 word-boundary segments of `text`, in order. A segment
may be a word, whitespace or punctuation: this is the exact partition the
standard's boundary test defines, not only its words.

```
wordSegments("can't stop")   // ["can't", " ", "stop"]
wordSegments("")             // []
```

### `words(text: string): array`

The word-like segments of `text`: the UAX #29 segments that contain a
letter, a digit, katakana or an ideographic underscore. Whitespace and
punctuation are skipped, so this is the word list a search or a titlecase
pass wants.

```
words("can't stop 3.14")     // ["can't", "stop", "3.14"]
words("👨‍👩‍👧‍👦!")             // []
```

### `wordCount(text: string): int`

The number of word-like segments in `text`, the count `words` returns.

```
wordCount("can't stop 3.14")   // 3
wordCount("!!!")               // 0
```

### `toUpper(text: string): string`

The full Unicode uppercase mapping of `text`: a character may expand to
several (`"ß"` -> `"SS"`, the `ﬁ` ligature -> `"FI"`), unlike the `upper`
string method, which applies the simple one.

```
toUpper("straße")     // "STRASSE"
toUpper("ﬁnal")       // "FINAL"
```

### `toLower(text: string): string`

The full Unicode lowercase mapping of `text`, including the Greek final
sigma chosen from context.

```
toLower("ΟΔΟΣ")       // "οδος"
toLower("İ")          // "i̇" (i plus a combining dot above)
```

### `toUpperLocale(text: string, locale: string): string`

`toUpper` with the case rules of `locale` (`tr`, `az` or `lt`; a BCP 47 tag
is accepted and only its primary subtag is read). Every other language gets
the root mapping.

```
toUpperLocale("istanbul", "tr")     // "İSTANBUL"
toUpperLocale("i\u0307", "lt")      // "I" (the dot is dropped)
```

### `toLowerLocale(text: string, locale: string): string`

`toLower` with the case rules of `locale` (`tr`, `az` or `lt`; a BCP 47 tag
is accepted and only its primary subtag is read). Every other language gets
the root mapping.

```
toLowerLocale("DİYARBAKIR", "tr")   // "diyarbakır"
toLowerLocale("I\u0300", "lt")      // "i̇̀" (the dot above is retained)
```

### `toTitle(text: string): string`

`text` with the first cased character of every word titlecased and the rest
of each word lowercased. Words are the UAX #29 word segments, so an
apostrophe stays inside `can't` and a hyphen separates two words. The title
mapping is Unicode's (`"ß"` -> `"Ss"`, `"ǆ"` -> `"ǅ"`), not the uppercase
one, and separators are preserved byte for byte.

Locale-specific titlecasing (Dutch `IJ`, Turkish `i`) is not provided; use
`toUpperLocale`/`toLowerLocale` for the locale-aware half.

```
toTitle("hello wORLD")   // "Hello World"
toTitle("o'neill")       // "O'neill"
toTitle("ßeta")          // "Sseta"
```

