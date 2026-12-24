/* IEEE double precision on integers: + - * / compare, conversions, text both ways */
#include "hc.h"

#define HIDDEN ((U64)1 << 52)
#define MASK (HIDDEN - 1)
#define SIGN ((U64)1 << 63)
#define INF ((U64)0x7FF << 52)
#define QNAN (INF | (U64)1 << 51)

static U64 shifted(U64 v, int n)	/* right, keeping what falls out as a sticky bit */
{
	if (n > 63)
		return v != 0;
	return n ? v >> n | ((v << (64 - n)) != 0) : v;
}
/* m has its top bit at 55 (or less, for small numbers): three more bits than fit */
static U64 pack(U64 sign, int e, U64 m)
{
	int low;

	if (!m)
		return sign;
	while (m >> 56) {
		m = m >> 1 | (m & 1);
		e++;
	}
	if (!(U32)(m >> 32) && e > 33) {
		m <<= 24;
		e -= 24;
	}
	while (!(m >> 55) && e > 1) {
		m <<= 1;
		e--;
	}
	if (e < 1) {
		m = shifted(m, 1 - e);
		e = 1;
	}
	low = (int)m & 7;
	m >>= 3;
	if (low > 4 || (low == 4 && (m & 1)))
		m++;
	if (m >> 53) {
		m >>= 1;
		e++;
	}
	if (e > 2046)
		return sign | INF;
	if (!(m >> 52))
		return sign | m;
	return sign | (U64)(U32)e << 52 | (m & MASK);
}
static int exponent(U64 a) { return (int)(a >> 52) & 2047; }
static int is_nan(U64 a) { return (a & ~SIGN) > INF; }
U64 hc_dadd(U64 a, U64 b)
{
	U64 s, t, ma, mb;
	int ea, eb;

	if ((a & ~SIGN) < (b & ~SIGN))
		t = a, a = b, b = t;
	ea = exponent(a);
	eb = exponent(b);
	if (ea == 2047) {
		if (is_nan(a) || (eb == 2047 && a != b))
			return QNAN;
		return a;
	}
	s = a & SIGN;
	ma = a & MASK;
	mb = b & MASK;
	if (ea) ma |= HIDDEN; else ea = 1;
	if (eb) mb |= HIDDEN; else eb = 1;
	ma <<= 3;
	mb = shifted(mb << 3, ea - eb);
	if ((a ^ b) & SIGN) {
		ma -= mb;
		if (!ma)
			return 0;
	} else
		ma += mb;
	if (!ma)
		return a & b & SIGN;
	return pack(s, ea, ma);
}
U64 hc_dsub(U64 a, U64 b) { return hc_dadd(a, b ^ SIGN); }
static U64 normal(U64 a, int *e)	/* mantissa with bit 52 set */
{
	U64 m = a & MASK;

	*e = exponent(a);
	if (*e)
		return m | HIDDEN;
	for (*e = 1; !(m >> 52); --*e)
		m <<= 1;
	return m;
}
U64 hc_dmul(U64 a, U64 b)
{
	U64 s = (a ^ b) & SIGN, x, y, hi, lo, mid;
	int ea, eb;

	if (exponent(a) == 2047 || exponent(b) == 2047) {
		if (is_nan(a) || is_nan(b) || !(a << 1) || !(b << 1))
			return QNAN;
		return s | INF;
	}
	if (!(a << 1) || !(b << 1))
		return s;
	x = normal(a, &ea);
	y = normal(b, &eb);
	lo = (U64)(U32)x * (U32)y;
	mid = (U64)(U32)(x >> 32) * (U32)y + (lo >> 32);
	hi = (U64)(U32)(x >> 32) * (U32)(y >> 32) + (mid >> 32);
	mid = (U64)(U32)mid + (U64)(U32)x * (U32)(y >> 32);
	hi += mid >> 32;
	lo = mid << 32 | (U32)lo;
	/* 106 bits in hi:lo, the top one at 104 or 105; wanted at 55 */
	x = hi << 15 | lo >> 49;
	if (lo << 15)
		x |= 1;
	return pack(s, ea + eb - 1023, x);
}
U64 hc_ddiv(U64 a, U64 b)
{
	U64 s = (a ^ b) & SIGN, x, y, q = 0;
	int ea, eb, i;

	if (is_nan(a) || is_nan(b))
		return QNAN;
	if (exponent(a) == 2047)
		return exponent(b) == 2047 ? QNAN : s | INF;
	if (exponent(b) == 2047)
		return s;
	if (!(b << 1))
		return a << 1 ? s | INF : QNAN;
	if (!(a << 1))
		return s;
	x = normal(a, &ea);
	y = normal(b, &eb);
	if (x < y) {
		x <<= 1;
		ea--;
	}
	for (i = 0; i < 56; i++) {
		q <<= 1;
		if (x >= y) {
			x -= y;
			q |= 1;
		}
		x <<= 1;
	}
	return pack(s, ea - eb + 1023, q | (x != 0));
}
/* a - trunc(a / b) * b, exactly */
U64 hc_dmod(U64 a, U64 b)
{
	U64 s = a & SIGN, x, y;
	int ea, eb;

	if (is_nan(a) || is_nan(b) || exponent(a) == 2047 || !(b << 1))
		return QNAN;
	if (exponent(b) == 2047 || !(a << 1))
		return a;
	x = normal(a, &ea);
	y = normal(b, &eb);
	for (; ea > eb; ea--) {
		if (x >= y)
			x -= y;
		x <<= 1;
	}
	if (ea == eb && x >= y)
		x -= y;
	if (ea < eb)
		return a;
	return pack(s, eb, x << 3);
}
int hc_dlt(U64 a, U64 b)
{
	if (is_nan(a) || is_nan(b) || !((a | b) << 1))
		return 0;
	if ((a ^ b) & SIGN)
		return (a & SIGN) != 0;
	return a & SIGN ? a > b : a < b;
}
int hc_deq(U64 a, U64 b) { return !is_nan(a) && !is_nan(b) && (a == b || !((a | b) << 1)); }
int hc_dle(U64 a, U64 b) { return hc_dlt(a, b) || hc_deq(a, b); }
U64 hc_itod(I64 v)
{
	U64 s = 0, m = v;
	int e = 1023 + 52;

	if (v < 0) {
		s = SIGN;
		m = 0 - m;
	}
	if (!m)
		return 0;
	if (m >> 53) {
		for (e += 3; m >> 56; e++)	/* m stands three bits higher here */
			m = m >> 1 | (m & 1);
		return pack(s, e, m);
	}
	return pack(s, e, m << 3);
}
U64 hc_utod(U64 v) { return v >> 63 ? hc_dmul(hc_itod(v >> 1 | (v & 1)), (U64)1024 << 52) : hc_itod(v); }
I64 hc_dtoi(U64 a)
{
	int e = exponent(a) - 1075;
	U64 m = (a & MASK) | HIDDEN;

	if (e < -52)
		return 0;
	if (e > 10)
		return SIGN;
	m = e < 0 ? m >> -e : m << e;
	return a & SIGN ? 0 - m : m;
}

/* ---- text: the exact decimal digits of a double ---- */
static U32 limb[190];
static char digit_text[800];
static int digits_of(U64 bits, int *point)
{
	int used = 1, n = 0, i, k, e = exponent(bits);
	U64 m = bits & MASK;
	U32 carry, mul;

	if (e) m |= HIDDEN; else e = 1;
	e -= 1075;
	if (!m) {
		digit_text[0] = '0';
		*point = 1;
		return 1;
	}
	while (!(m & 1) && e < 0) {
		m >>= 1;
		e++;
	}
	limb[0] = (U32)(m % 10000);
	for (m /= 10000; m; m /= 10000)
		limb[used++] = (U32)(m % 10000);
	for (i = e < 0 ? -e : e; i > 0; i -= k) {
		k = i > 4 ? 4 : i;		/* 5^4 or 2^4 at once */
		mul = 1;
		for (n = 0; n < k; n++)
			mul *= e < 0 ? 5 : 2;
		carry = 0;
		for (n = 0; n < used; n++) {
			U32 v = limb[n] * mul + carry;
			limb[n] = v % 10000;
			carry = v / 10000;
		}
		if (carry)
			limb[used++] = carry;
	}
	n = 0;
	for (k = used - 1; k >= 0; k--) {
		U32 d = 1000;
		for (; d; d /= 10) {
			int c = limb[k] / d % 10;
			if (n || c)
				digit_text[n++] = '0' + c;
		}
	}
	*point = n + (e < 0 ? e : 0);
	return n;
}
static int round_digits(char *d, int n, int *point, int keep)
{
	int i, up;

	if (keep >= n)
		return n;
	if (keep < 0)
		return 0;
	up = d[keep] > '5';
	if (d[keep] == '5') {
		for (i = keep + 1; i < n; i++)
			if (d[i] != '0')
				up = 1;
		if (keep && (d[keep - 1] & 1))
			up = 1;
	}
	if (!up)
		return keep;
	for (i = keep - 1; i >= 0 && d[i] == '9'; i--)
		d[i] = '0';
	if (i >= 0) {
		d[i]++;
		return keep;
	}
	for (i = keep; i > 0; i--)
		d[i] = d[i - 1];
	d[0] = '1';
	++*point;
	return keep + 1;
}
/* conv f, e or g as C has them; out needs 400 bytes and the precision */
void hc_dtoa(U64 bits, int prec, int conv, char *out)
{
	char *p = out, *d = digit_text, *w;
	int n, point, e, i, style = conv;

	if (bits & SIGN)
		*p++ = '-';
	bits &= ~SIGN;
	if (bits >= INF) {
		for (w = bits > INF ? "nan" : "inf"; (*p++ = *w++); )
			;
		return;
	}
	if (prec < 0)
		prec = 6;
	n = digits_of(bits, &point);
	if (conv == 'g') {
		if (!prec)
			prec = 1;
		n = round_digits(d, n, &point, prec);
		e = bits ? point - 1 : 0;
		style = e < -4 || e >= prec ? 'e' : 'f';
		prec = style == 'e' ? prec - 1 : prec - 1 - e;
	} else
		n = round_digits(d, n, &point, conv == 'e' ? prec + 1 : point + prec);
	e = bits ? point - 1 : 0;
	if (style == 'e') {
		*p++ = n ? d[0] : '0';
		if (prec > 0)
			*p++ = '.';
		for (i = 1; i <= prec; i++)
			*p++ = i < n ? d[i] : '0';
	} else {
		if (point <= 0)
			*p++ = '0';
		for (i = 0; i < point; i++)
			*p++ = i < n ? d[i] : '0';
		if (prec > 0)
			*p++ = '.';
		for (i = 0; i < prec; i++)
			*p++ = point + i >= 0 && point + i < n ? d[point + i] : '0';
	}
	if (conv == 'g' && prec > 0) {
		while (p[-1] == '0')
			p--;
		if (p[-1] == '.')
			p--;
	}
	if (style == 'e') {
		*p++ = 'e';
		*p++ = e < 0 ? '-' : '+';
		if (e < 0)
			e = -e;
		if (e > 99)
			*p++ = '0' + e / 100;
		*p++ = '0' + e / 10 % 10;
		*p++ = '0' + e % 10;
	}
	*p = 0;
}
/* 64-bit mantissas for reading text: *m has its top bit set, the value is *m * 2^*e */
static void wide_normal(U64 *m, int *e)
{
	while (!(*m >> 63)) {
		*m <<= 1;
		--*e;
	}
}
static void wide_mul(U64 *m, int *e, U64 b, int be)
{
	U64 lo = (U64)(U32)*m * (U32)b, mid = (U64)(U32)(*m >> 32) * (U32)b + (lo >> 32), hi;

	hi = (U64)(U32)(*m >> 32) * (U32)(b >> 32) + (mid >> 32);
	mid = (U64)(U32)mid + (U64)(U32)*m * (U32)(b >> 32);
	hi += mid >> 32;
	*m = hi;
	*e += be + 64;
	if ((U32)mid || (U32)lo) {
		if (!(hi >> 63)) {	/* one more bit is needed: take it */
			*m = hi << 1 | ((U32)mid >> 31);
			--*e;
			if ((U32)mid << 1 || (U32)lo)
				*m |= 1;
			return;
		}
		*m |= 1;
	}
	wide_normal(m, e);
}
static void wide_div(U64 *m, int *e, U64 b, int be)
{
	U64 x = *m, q = 1;
	int i, top = 0;

	*e -= be + 63;
	if (x < b) {
		top = 1;	/* x is below b, so the bit pushed out is one */
		x <<= 1;
		--*e;
	}
	x -= b;			/* the first bit of the quotient */
	for (i = 1; i < 64; i++) {
		top = (int)(x >> 63);
		x <<= 1;
		q <<= 1;
		if (top || x >= b) {
			x -= b;
			q |= 1;
		}
	}
	(void)top;
	*m = q | (x != 0);
}
/* rounded right for up to 19 digits and powers up to 27; beyond that nearly always */
U64 hc_strtod(char *s, char **end)
{
	U64 m = 0, p;
	int e = 0, x = 0, neg = 0, eneg = 0, dot = 0, b = 0, pb;

	if (*s == '-' || *s == '+')
		neg = *s++ == '-';
	for (; (*s >= '0' && *s <= '9') || (*s == '.' && !dot && s[1] != '.'); s++) {
		if (*s == '.') {
			dot = 1;
			continue;
		}
		if (m < (U64)1800000000 * 1000000000) {
			m = m * 10 + (*s - '0');
			e -= dot;
		} else
			e += !dot;
	}
	if ((*s | 32) == 'e') {
		s++;
		if (*s == '-' || *s == '+')
			eneg = *s++ == '-';
		for (; *s >= '0' && *s <= '9'; s++)
			if (x < 1000)
				x = x * 10 + *s - '0';
		e += eneg ? -x : x;
	}
	if (end)
		*end = s;
	if (!m)
		return neg ? SIGN : 0;
	wide_normal(&m, &b);
	eneg = e < 0;
	if (eneg)
		e = -e;
	if (e > 700)
		e = 700;
	while (e) {
		x = e > 27 ? 27 : e;	/* 10^27 is 5^27 * 2^27, which fits */
		e -= x;
		for (p = 1, pb = x; x; x--)
			p *= 5;
		wide_normal(&p, &pb);
		if (eneg)
			wide_div(&m, &b, p, pb);
		else
			wide_mul(&m, &b, p, pb);
	}
	return pack(neg ? SIGN : 0, b + 63 + 1023, m >> 8 | ((m & 255) != 0));
}
