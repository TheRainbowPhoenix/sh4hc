// What makes HolyC HolyC
class Animal { U8 *name; I64 legs; };
class Dog : Animal { F64 weight; };	// inherits

Dog rex;
rex.name = "Rex";
rex.legs = 4;
rex.weight = 12.5;
"%s has %d legs, %.2f kg, %d bytes\n", rex.name, rex.legs, rex.weight, sizeof(Dog);

I64 i = 7;
if (5 < i < 10) "5 < %d < 10\n", i;		// chained comparison
"%d %d\n", 1 + 2 << 3, (2 ` 10)(I64);		// shifts first; ` is power

I64 x = 0x1122334455667788;
"%X %X %X\n", x.u8[0], x.u16[1], x.i32[1];	// parts of a number, lowest first
"%c%c\n", 'AB', 'CD';				// up to 8 characters in one constant

U0 Kind(I64 n)
{
  switch (n) {
    case 0: "zero"; break;
    case 1...3: "few"; break;			// a range
    start:
      "[";
      case 10: "ten"; break;
      case 11: "eleven"; break;
    end:
      "]";
      break;
    default: "%d?", n;
  }
  "\n";
}
for (i = 0; i < 13; i += 2) Kind(i);
Kind(11);

I64 Sum(...)
{
  I64 i, s = 0;
  for (i = 0; i < argc; i++) s += argv[i];
  return s;
}
"%d\n", Sum(1, 2, 3, 4);

U0 Risky(I64 n) { if (n > 2) throw('TooBig'); "%d fine\n", n; }
try {
  for (i = 0; i < 5; i++) Risky(i);
} catch
  "caught %c\n", Fs->except_ch;

"%b %,d %08X %e\n", 10, 1234567, 48879, 1234.5;
"%.10f %.10f %.10f\n", Sin(1), Exp(1), Sqrt(2);
