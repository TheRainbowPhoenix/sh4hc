// Statements run as they are read; a string on its own is printed.
"Hello from HolyC on SH4\n";
'JIT\n';

U0 Greet(U8 *who="World", I64 times=2)
{
  I64 i;
  for (i = 0; i < times; i++)
    "%d: Hello %s\n", i + 1, who;
}
Greet;			// no parentheses needed
Greet("Terry");
Greet(, 1);
