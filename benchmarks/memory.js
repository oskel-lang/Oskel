// Benchmark: hold n strings live at once and sum their lengths. Same algorithm
// as `memory.oskl`: the array of live strings is what the peak RSS compares.
const n = 200000;
const xs = [];
for (let i = 0; i < n; i++) {
  xs.push("item-" + i + "-padpadpad");
}
let total = 0;
for (const x of xs) {
  total += x.length;
}
console.log(total);
