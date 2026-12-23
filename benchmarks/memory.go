// Benchmark: hold n strings live at once and sum their lengths. Same algorithm
// as `memory.oskl`: the slice of live strings is what the peak RSS compares.
package main

import (
"fmt"
"strconv"
)

func main() {
const n = 200000
xs := make([]string, 0, n)
for i := 0; i < n; i++ {
xs = append(xs, "item-"+strconv.Itoa(i)+"-padpadpad")
}
total := 0
for _, x := range xs {
total += len(x)
}
fmt.Println(total)
}
