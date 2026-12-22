/* A shared object with one of each thing the loader reads, for elf-fuzz.c */
extern int known(void), unknown(int);
extern int unknown_data;
extern int weak_one(void) __attribute__((weak));
static __thread int tls_a = 5;
__thread int tls_b[10];
int table[8] = { 1, 2, 3 };
int *pointers[6] = { &table[0], &table[1], &table[2], &table[3], &table[4], &unknown_data };
int (*functions[3])(void) = { known, weak_one, known };
int zeroed[4000];
static int one(void) { return 1; }
static int two(void) { return 2; }
static int (*pick(void))(void) { return table[0] ? one : two; }
int picked(void) __attribute__((ifunc("pick")));
__attribute__((constructor)) static void begin(void) { zeroed[1] = 7; }
__attribute__((destructor)) static void finish(void) { zeroed[1] = 0; }
int answer(int x) { return x + unknown(x) + known() + picked() + tls_a + tls_b[x & 7] + zeroed[x & 63]; }
