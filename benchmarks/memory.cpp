// Benchmark: hold n strings live at once and sum their lengths. Same algorithm
// as `memory.oskl`: the vector of live `std::string`s is what the peak RSS
// compares.
#include <cstdio>
#include <string>
#include <vector>

int main() {
  const int n = 200000;
  std::vector<std::string> xs;
  xs.reserve(static_cast<std::size_t>(n));
  for (int i = 0; i < n; i++) {
    xs.push_back("item-" + std::to_string(i) + "-padpadpad");
  }
  std::size_t total = 0;
  for (const std::string& x : xs) total += x.size();
  std::printf("%zu\n", total);
  return 0;
}
