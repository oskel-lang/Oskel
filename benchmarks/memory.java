// Benchmark: hold n strings live at once and sum their lengths. Same algorithm
// as `memory.oskl`: the array of live strings is what the peak RSS compares.
public class memory {
  public static void main(String[] args) {
    final int n = 200000;
    String[] xs = new String[n];
    for (int i = 0; i < n; i++) {
      xs[i] = "item-" + i + "-padpadpad";
    }
    long total = 0;
    for (String x : xs) {
      total += x.length();
    }
    System.out.println(total);
  }
}
