// F64 is real 64-bit floating point, in software
F64 x, y;
for (y = 1.2; y > -1.3; y -= 0.2) {
  for (x = -2.0; x < 0.6; x += 0.05) {
    F64 a = 0, b = 0, t;
    I64 n = 0;
    while (n < 20 && a * a + b * b < 4) { t = a * a - b * b + x; b = 2 * a * b + y; a = t; n++; }
    PutChars(" .:-=+*#%@"(U8 *)[n / 2 % 10]);
  }
  "\n";
}
