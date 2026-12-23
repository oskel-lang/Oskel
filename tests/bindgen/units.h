// The vocabulary cases the end-to-end fixture does not reach: literal macros of
// every shape, the macro/function collision, byte pointers, an array parameter
// and the typedef-named anonymous struct. `tests/check_bindgen_units.cmake`
// reads the generated module and checks the exact lines; the same run feeds it
// back to `oskel -c`.

#define ANSWER 42
#define HEX 0xFF
#define OCT 0755
#define NEG -7
#define FLOAT 1.5f
#define EXP 1e3
#define STR "ok"
#define CH 'A'
#define FN(x) ((x) + 1)
#define EXPR (1 << 2)
#define EMPTY
#define for 1

int ANSWER(void);

typedef struct {
  int quot;
  int rem;
} div_t;

div_t div(int num, int denom);

struct Point {
  int x;
  int y;
};

struct Point make(int x, int y);
int use(struct Point p);

enum Color { RED, GREEN = 5, BLUE, NEGV = -2, AFTER };
enum Color pick(int seed);

void text(char* out);
void bytes(unsigned char* out);
int sum(int values[], int n);
int apply(int (*cb)(int), int n);
int printf(const char* fmt, ...);

long a(void);
unsigned long b(void);
long long c(void);
unsigned long long d(void);
wchar_t e(void);

typedef unsigned long count_t;
count_t length(const char* s);
