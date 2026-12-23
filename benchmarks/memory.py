"""Benchmark: hold n strings live at once and sum their lengths.

Same algorithm as `memory.oskl`: the list of live strings is what the peak RSS
compares, so every part is built on its own and kept.
"""

n = 200000
xs = []
for i in range(n):
    xs.append(f"item-{i}-padpadpad")

total = 0
for x in xs:
    total += len(x)

print(total)
