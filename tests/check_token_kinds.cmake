# The token vocabulary of the self-hosted lexer is the C++ lexer's.
#
# `compiler/src/oskelc/token.oskl` spells every token kind and every keyword a
# second time, so a kind added to `src/frontend/lexer.h` (or a keyword added to
# `kKeywords` in `src/frontend/lexer.cpp`) without its Oskel copy would be a
# silent gap: the C++ side keeps lexing and the self-hosted one names a token
# its own table does not declare. The comparison is exact -- same entries, same
# order -- and it covers `tokenKindName`, which is what the dump prints.
#
# Interface: -DROOT=<repository root>
#
# Each table is read whole and split on newlines by hand. A line that ends in
# `];` must not survive as a list element: CMake splits a list element on its
# `;` when the list is interpolated, so a closing bracket arriving with its
# semicolon once swallowed every line after an array. Nothing here relies on a
# line ending in `;`, and the comparisons travel quoted so a list is compared as
# a whole rather than entry by entry.

if(NOT DEFINED ROOT)
  message(FATAL_ERROR "check_token_kinds: ROOT is not set")
endif()

set(header "${ROOT}/src/frontend/lexer.h")
set(cpp "${ROOT}/src/frontend/lexer.cpp")
set(oskel "${ROOT}/compiler/src/oskelc/token.oskl")
foreach(file "${header}" "${cpp}" "${oskel}")
  if(NOT EXISTS "${file}")
    message(FATAL_ERROR "check_token_kinds: missing ${file}")
  endif()
endforeach()

file(READ "${header}" header_text)
file(READ "${cpp}" cpp_text)
file(READ "${oskel}" oskel_text)

# --- The `Tok` enumerators, in declaration order -----------------------------

string(REGEX MATCH "enum class Tok \\{[^}]*\\}" enum_block "${header_text}")
if(enum_block STREQUAL "")
  message(FATAL_ERROR "check_token_kinds: no `enum class Tok` block in ${header}")
endif()
string(REPLACE "\n" ";" enum_lines "${enum_block}")
set(enum_names)
foreach(line IN LISTS enum_lines)
  string(REGEX REPLACE "//.*$" "" code "${line}")
  string(STRIP "${code}" code)
  string(REGEX REPLACE ",$" "" code "${code}")
  if(code MATCHES "^[A-Z][A-Za-z0-9_]*$")
    list(APPEND enum_names "${code}")
  endif()
endforeach()
list(LENGTH enum_names enum_count)
if(enum_count EQUAL 0)
  message(FATAL_ERROR "check_token_kinds: no enumerator read from ${header}")
endif()

# --- `tokenKindName`: one `case Tok::X:` and its spelling --------------------

string(REGEX MATCH "const char\\* tokenKindName\\(Tok type\\) \\{[^}]*\\}" name_block "${cpp_text}")
if(name_block STREQUAL "")
  message(FATAL_ERROR "check_token_kinds: no `tokenKindName` body in ${cpp}")
endif()
string(REPLACE "\n" ";" name_lines "${name_block}")
set(kind_names)
set(pending "")
foreach(line IN LISTS name_lines)
  if(line MATCHES "case Tok::([A-Za-z0-9_]+):")
    set(pending "${CMAKE_MATCH_1}")
    continue()
  endif()
  if(NOT pending STREQUAL "" AND line MATCHES "return \"([A-Za-z0-9_]+)\"")
    list(APPEND kind_names "${CMAKE_MATCH_1}")
    set(pending "")
  endif()
endforeach()
list(LENGTH kind_names kind_count)
if(kind_count EQUAL 0)
  message(FATAL_ERROR "check_token_kinds: no `case` read from tokenKindName in ${cpp}")
endif()

# --- `kKeywords` in `src/frontend/lexer.cpp` ---------------------------------

# The entries are `{"word", Tok::Kind}` pairs, so the block ends at the `};`
# after them, not at the first closing brace: nothing inside carries a `;`.
string(REGEX MATCH "const Keyword kKeywords\\[\\] = \\{[^;]*;" keyword_block "${cpp_text}")
if(keyword_block STREQUAL "")
  message(FATAL_ERROR "check_token_kinds: no `kKeywords` table in ${cpp}")
endif()
string(REPLACE "\n" ";" keyword_lines "${keyword_block}")
set(cpp_keywords)
foreach(line IN LISTS keyword_lines)
  string(REGEX MATCHALL "\\{\"[a-z]+\",[ \t]*Tok::[A-Za-z0-9_]+\\}" line_pairs "${line}")
  foreach(pair IN LISTS line_pairs)
    string(REGEX REPLACE "\\{\"([a-z]+)\",[ \t]*Tok::([A-Za-z0-9_]+)\\}" "\\1=\\2" entry "${pair}")
    list(APPEND cpp_keywords "${entry}")
  endforeach()
endforeach()
list(LENGTH cpp_keywords cpp_keyword_count)
if(cpp_keyword_count EQUAL 0)
  message(FATAL_ERROR "check_token_kinds: no keyword read from ${cpp}")
endif()

# --- The Oskel copies --------------------------------------------------------

string(REGEX MATCH "let kTokenKinds: array = \\[[^]]*\\]" kinds_block "${oskel_text}")
if(kinds_block STREQUAL "")
  message(FATAL_ERROR "check_token_kinds: no `kTokenKinds` array in ${oskel}")
endif()
string(REGEX MATCHALL "\"([A-Za-z0-9_]+)\"" oskel_quoted "${kinds_block}")
set(oskel_kinds)
foreach(entry IN LISTS oskel_quoted)
  string(REGEX REPLACE "\"([A-Za-z0-9_]+)\"" "\\1" name "${entry}")
  list(APPEND oskel_kinds "${name}")
endforeach()

string(REGEX MATCH "let kKeywords: map = \\{[^}]*\\}" keywords_block "${oskel_text}")
if(keywords_block STREQUAL "")
  message(FATAL_ERROR "check_token_kinds: no `kKeywords` map in ${oskel}")
endif()
string(REGEX MATCHALL "\"[a-z]+\": \"[A-Za-z0-9_]+\"" oskel_pairs "${keywords_block}")
set(oskel_keywords)
foreach(entry IN LISTS oskel_pairs)
  string(REGEX REPLACE "\"([a-z]+)\": \"([A-Za-z0-9_]+)\"" "\\1=\\2" pair "${entry}")
  list(APPEND oskel_keywords "${pair}")
endforeach()

list(LENGTH oskel_kinds oskel_kind_count)
if(oskel_kind_count EQUAL 0)
  message(FATAL_ERROR "check_token_kinds: no kind read from ${oskel}")
endif()
list(LENGTH oskel_keywords oskel_keyword_count)
if(oskel_keyword_count EQUAL 0)
  message(FATAL_ERROR "check_token_kinds: no keyword read from ${oskel}")
endif()

# --- The comparisons ---------------------------------------------------------

function(compare_lists label expected actual)
  if(NOT "${expected}" STREQUAL "${actual}")
    list(LENGTH expected expected_count)
    list(LENGTH actual actual_count)
    set(detail "")
    set(limit ${expected_count})
    if(actual_count LESS expected_count)
      set(limit ${actual_count})
    endif()
    set(at 0)
    while(at LESS limit)
      list(GET expected ${at} expected_entry)
      list(GET actual ${at} actual_entry)
      if(NOT expected_entry STREQUAL actual_entry)
        string(APPEND detail "\n  at ${at}: expected '${expected_entry}', found '${actual_entry}'")
        break()
      endif()
      math(EXPR at "${at} + 1")
    endwhile()
    if(detail STREQUAL "")
      string(APPEND detail "\n  ${expected_count} entries expected, ${actual_count} found")
    endif()
    message(FATAL_ERROR "check_token_kinds: ${label} differs${detail}")
  endif()
endfunction()

# The lists travel quoted: an unquoted `"${list}"` expands into one argument per
# entry, and the function would compare two single entries instead of the lists.
compare_lists("the enum order and tokenKindName" "${enum_names}" "${kind_names}")
compare_lists("tokenKindName and kTokenKinds" "${kind_names}" "${oskel_kinds}")
compare_lists("kKeywords and the Oskel kKeywords map" "${cpp_keywords}" "${oskel_keywords}")

# A keyword whose kind is not a declared token would bind a spelling to a name
# the table cannot describe.
foreach(pair IN LISTS cpp_keywords)
  string(REGEX REPLACE "^[a-z]+=" "" kind "${pair}")
  list(FIND kind_names "${kind}" at)
  if(at EQUAL -1)
    message(FATAL_ERROR "check_token_kinds: keyword '${pair}' names an unknown kind '${kind}'")
  endif()
endforeach()
