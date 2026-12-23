-- Benchmark: hold n strings live at once and sum their lengths. Same algorithm
-- as `memory.oskl`; `string.format("%d")` for the reason `arith.lua` documents.
local n = 200000
local xs = {}
for i = 0, n - 1 do
  xs[i + 1] = "item-" .. i .. "-padpadpad"
end
local total = 0
for i = 1, n do
  total = total + #xs[i]
end
print(string.format("%d", total))
