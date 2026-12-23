// Benchmark: hold n strings live at once and sum their lengths. Same algorithm
// as `memory.oskl`: the vector of live `String`s is what the peak RSS compares.
fn main() {
    let n: usize = 200_000;
    let mut xs: Vec<String> = Vec::with_capacity(n);
    for i in 0..n {
        xs.push(format!("item-{}-padpadpad", i));
    }
    let mut total: usize = 0;
    for x in &xs {
        total += x.len();
    }
    println!("{}", total);
}
