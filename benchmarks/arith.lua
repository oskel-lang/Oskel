-- Benchmark: a 20 000 000-iteration integer loop. Same algorithm as
-- `arith.oskl`.
--
-- `string.format("%d")` rather than `..`: Lua 5.4 keeps an integer subtype and
-- prints all fifteen digits, while LuaJIT's `tostring` formats a double with
-- `%.14g` and answers `3.9999998e+14` for the same value, which the runner
-- reads as a divergence and refuses to time.
local s = 0
for i = 0, 20000000 - 1 do
  s = s + i * 2
end
print(string.format("arith %d", s))
