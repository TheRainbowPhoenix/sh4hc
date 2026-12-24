#define N 8000
U8 flags[N + 1];
I64 Sieve()
{
  I64 i, k, count = 0;
  MemSet(flags, 1, N + 1);
  for (i = 2; i <= N; i++)
    if (flags[i]) {
      count++;
      for (k = i + i; k <= N; k += i) flags[k] = 0;
    }
  return count;
}
I64 Fib(I64 n) { if (n < 2) return n; return Fib(n - 1) + Fib(n - 2); }
"%d primes\n", Sieve;
"Fib(20) = %d\n", Fib(20);
