/* the library of a HolyC program.  A builtin gets the address of its arguments, 8 bytes each. */
#include "hc.h"

typedef unsigned long ADDRESS;
#define PTR(v) ((char *)(ADDRESS)(U32)(v))
void hc_exit(int status);
I64 hc_millis(void);
void hc_sleep(int ms);

/* ---- integers ---- */
void hc_throw(I64 v);
int hc_div32(int a, int b)
{
	if (!b)
		hc_throw(0x6F72655A766944LL);	/* 'DivZero' */
	return b == -1 ? 0 - a : a / b;
}
int hc_mod32(int a, int b)
{
	if (!b)
		hc_throw(0x6F72655A766944LL);
	return b == -1 ? 0 : a % b;
}
I64 hc_div(I64 a, I64 b)
{
	if (a == (int)a && b == (int)b && (int)b != -1)
		return hc_div32((int)a, (int)b);
	return a / b;
}
I64 hc_mod(I64 a, I64 b)
{
	if (a == (int)a && b == (int)b)
		return hc_mod32((int)a, (int)b);
	return b == -1 ? 0 : a % b;
}
I64 hc_divu(U64 a, U64 b)
{
	if (!b)
		hc_div32(0, 0);
	return a / b;
}
I64 hc_modu(U64 a, U64 b)
{
	if (!b)
		hc_div32(0, 0);
	return a % b;
}
I64 hc_shl(U64 a, I64 n) { return a << ((int)n & 63); }
I64 hc_shr(I64 a, I64 n) { return a >> ((int)n & 63); }
I64 hc_shru(U64 a, I64 n) { return a >> ((int)n & 63); }

/* ---- exceptions: try { } leaves a place to come back to ---- */
struct task { I64 except_ch; int catch_except, pad; };
struct task hc_task;
struct task *hc_fs = &hc_task;
static U32 *handler;
#ifdef __SH4CC__
__asm__ int hc_save(U32 *b)
{
	"	mov.l r8,@r4"
	"	mov.l r9,@(4,r4)"
	"	mov.l r10,@(8,r4)"
	"	mov.l r11,@(12,r4)"
	"	mov.l r12,@(16,r4)"
	"	mov.l r13,@(20,r4)"
	"	mov.l r14,@(24,r4)"
	"	mov.l r15,@(28,r4)"
	"	sts pr,r0"
	"	mov.l r0,@(32,r4)"
	"	rts"
	"	mov #0,r0"
}
__asm__ void hc_restore(U32 *b, int value)
{
	"	mov.l @r4,r8"
	"	mov.l @(4,r4),r9"
	"	mov.l @(8,r4),r10"
	"	mov.l @(12,r4),r11"
	"	mov.l @(16,r4),r12"
	"	mov.l @(20,r4),r13"
	"	mov.l @(24,r4),r14"
	"	mov.l @(28,r4),r15"
	"	mov.l @(32,r4),r0"
	"	lds r0,pr"
	"	rts"
	"	mov r5,r0"
}
/* hc_save() for the caller, after the chain was updated: what calls this must be a tail call */
int hc_link(U32 *b)
{
	b[9] = (U32)handler;
	handler = b;
	return 0;
}
__asm__ int hc_try(U32 *b)
{
	"	mov.l r8,@r4"
	"	mov.l r9,@(4,r4)"
	"	mov.l r10,@(8,r4)"
	"	mov.l r11,@(12,r4)"
	"	mov.l r12,@(16,r4)"
	"	mov.l r13,@(20,r4)"
	"	mov.l r14,@(24,r4)"
	"	mov.l r15,@(28,r4)"
	"	sts pr,r0"
	"	mov.l r0,@(32,r4)"
	"	mov.l @(link,pc),r0"
	"	jmp @r0"
	"	nop"
	"	.align 4"
	"link:	.data.l _hc_link"
}
#else
int hc_try(U32 *b) { (void)b; return 0; }
void hc_restore(U32 *b, int value) { (void)b; (void)value; hc_exit(3); }
#endif
void hc_untry(void)
{
	if (handler)
		handler = (U32 *)PTR(handler[9]);
}
void hc_no_handlers(void) { handler = 0; }
void hc_uncaught(I64 v);
void hc_throw(I64 v)
{
	U32 *b = handler;

	hc_task.except_ch = v;
	if (!b)
		hc_uncaught(v);
	handler = (U32 *)PTR(b[9]);
	hc_restore(b, 1);
}
I64 hcl_throw(I64 *a) { hc_throw(a[0]); return 0; }
void hc_undefined(void)
{
	out_text("Call of a function that was never defined\n", 42);
	hc_throw(0x66656455);	/* 'Udef' */
}

/* ---- memory: first fit, neighbours joined when passed ---- */
#ifndef HC_HEAP
#define HC_HEAP HEAP_MAX
#endif
struct chunk { struct chunk *next; int size, used, pad; };
static U32 heap[HC_HEAP / 4];
static int heap_ready, heap_used;
int hc_heap_used(void) { return heap_used; }
static char *allocate(I64 want)
{
	struct chunk *c = (struct chunk *)heap, *r;
	int n = ((int)want + 15) & ~15;

	if (want < 0 || want > HC_HEAP)
		return 0;
	if (!heap_ready) {
		heap_ready = 1;
		c->next = 0;
		c->size = HC_HEAP - sizeof(*c);
		c->used = 0;
	}
	for (; c; c = c->next) {
		if (c->used)
			continue;
		while (c->next && !c->next->used) {
			c->size += c->next->size + sizeof(*c);
			c->next = c->next->next;
		}
		if (c->size < n)
			continue;
		if (c->size > n + 2 * (int)sizeof(*c)) {
			r = (struct chunk *)((char *)(c + 1) + n);
			r->next = c->next;
			r->size = c->size - n - sizeof(*c);
			r->used = 0;
			c->next = r;
			c->size = n;
		}
		c->used = 1;
		heap_used += c->size;
		return (char *)(c + 1);
	}
	return 0;
}
I64 hcl_MAlloc(I64 *a)
{
	char *p = allocate(a[0]);

	if (!p)
		hc_throw(0x4D654D74754FLL);	/* 'OutMem' */
	return (U32)(ADDRESS)p;
}
I64 hcl_CAlloc(I64 *a)
{
	char *p = PTR(hcl_MAlloc(a));
	int i;

	for (i = 0; i < (int)a[0]; i++)
		p[i] = 0;
	return (U32)(ADDRESS)p;
}
I64 hcl_Free(I64 *a)
{
	struct chunk *c = (struct chunk *)PTR(a[0]);

	if (c && c[-1].used == 1) {
		c[-1].used = 0;
		heap_used -= c[-1].size;
	}
	return 0;
}
I64 hcl_MSize(I64 *a) { return a[0] ? ((struct chunk *)PTR(a[0]))[-1].size : 0; }

/* ---- printing ---- */
static char *sink;	/* a string, or the console if 0 */
static char line[128];
static int line_n;
static void flush(void)
{
	if (line_n)
		out_text(line, line_n);
	line_n = 0;
}
static void put(int c)
{
	if (sink) {
		*sink++ = c;
		return;
	}
	line[line_n++] = c;
	if (line_n == 128)
		flush();
}
static void field(char *s, int n, int width, int left, int zero)
{
	int i = 0;

	if (zero && !left && (*s == '-')) {
		put('-');
		i = 1;
		width--;
	}
	n -= i;
	for (; !left && width > n; width--)
		put(zero ? '0' : ' ');
	for (; n > 0; n--, width--)
		put(s[i++]);
	for (; width > 0; width--)
		put(' ');
}
static int number_text(char *end, U64 v, int radix, int upper, int commas)
{
	char *p = end;
	int n = 0;

	do {
		U32 d;
		if (!(U32)(v >> 32)) {	/* most are small */
			d = (U32)v % radix;
			v = (U32)v / radix;
		} else {
			d = (U32)(v % radix);
			v = v / radix;
		}
		if (commas && n && n % 3 == 0)
			*--p = ',';
		n++;
		*--p = (upper ? "0123456789ABCDEF" : "0123456789abcdef")[d];
	} while (v);
	return end - p;
}
/* DolDoc's $FG,4$ as a terminal's colour, $$ is one $; the length less one, or 0 if it is only a $ */
static int markup(char *f)
{
	static char map[] = { 0, 4, 2, 6, 1, 5, 3, 7 };
	int n, v = -1;

	if (f[1] == '$') {
		put('$');
		return 1;
	}
	for (n = 1; f[n] && f[n] != '$' && f[n] != '\n'; n++)
		if (f[n] >= '0' && f[n] <= '9')
			v = (v < 0 ? 0 : v) * 10 + f[n] - '0';
	if (f[n] != '$')
		return 0;
	if (f[1] == 'F' && f[2] == 'G') {
		put(27);
		put('[');
		if (v < 0)
			put('0');
		else {
			put(v & 8 ? '9' : '3');
			put('0' + map[v & 7]);
		}
		put('m');
	}
	return n;
}
/* the format in f, arguments from a */
static void format(char *f, I64 *a, int count)
{
	static char text[760];
	char *s;
	int left, zero, commas, width, prec, n, c, i, neg;
	I64 v;

	for (; (c = *f & 255); f++) {
		if (c == '$' && !sink && (n = markup(f))) {
			f += n;
			continue;
		}
		if (c != '%') {
			put(c);
			continue;
		}
		left = zero = commas = width = 0;
		prec = -1;
		for (f++; ; f++)
			if (*f == '-') left = 1;
			else if (*f == '0') zero = 1;
			else if (*f == ',') commas = 1;
			else break;
		if (*f == '*') {
			width = count-- > 0 ? (int)*a++ : 0;
			f++;
		}
		for (; *f >= '0' && *f <= '9'; f++)
			width = width * 10 + *f - '0';
		if (*f == '.') {
			prec = 0;
			f++;
			if (*f == '*') {
				prec = count-- > 0 ? (int)*a++ : 0;
				f++;
			}
			for (; *f >= '0' && *f <= '9'; f++)
				prec = prec * 10 + *f - '0';
		}
		for (; *f == 'l' || *f == 'h' || *f == ','; f++)
			if (*f == ',')
				commas = 1;
		if (*f == '%') {
			put('%');
			continue;
		}
		if (!*f)
			break;
		if (count-- <= 0) {
			put('?');
			continue;
		}
		v = *a++;
		s = text;
		n = 0;
		switch (*f) {
		case 'd': case 'i': case 'u':
			neg = *f != 'u' && v < 0;
			n = number_text(text + 80, neg ? 0 - (U64)v : (U64)v, 10, 0, commas);
			s = text + 80 - n;
			if (neg)
				*--s = '-', n++;
			break;
		case 'x': case 'X':
			n = number_text(text + 80, v, 16, *f == 'X', 0);
			s = text + 80 - n;
			break;
		case 'b':
			n = number_text(text + 80, v, 2, 0, 0);
			s = text + 80 - n;
			break;
		case 'p': case 'P':
			n = number_text(text + 80, v, 16, 1, 0);
			s = text + 80 - n;
			for (; n < 8; n++)
				*--s = '0';
			break;
		case 'c': case 'C':
			for (i = 0; i < 8 && (U32)(v >> (8 * i)) & 255; i++)
				text[n++] = (char)(v >> (8 * i));
			break;
		case 's':
			s = PTR(v);
			if (!s)
				s = "";
			for (n = 0; s[n] && n != prec; n++)
				;
			break;
		case 'f': case 'e': case 'g': case 'n':
			if (prec > 300)
				prec = 300;
			hc_dtoa(v, prec, *f == 'n' ? 'e' : *f, text);
			for (n = 0; text[n]; n++)
				;
			break;
		default:
			put('%');
			text[0] = *f;
			n = 1;
		}
		field(s, n, width, left, zero && *f != 's' && *f != 'c');
	}
}
I64 hcl_Print(I64 *a)
{
	char *was = sink;

	sink = 0;
	format(PTR(a[0]), a + 2, (int)a[1]);
	flush();
	sink = was;
	return 0;
}
I64 hcl_StrPrint(I64 *a)
{
	sink = PTR(a[0]);
	format(PTR(a[1]), a + 3, (int)a[2]);
	*sink = 0;
	sink = 0;
	return a[0];
}
I64 hcl_CatPrint(I64 *a)
{
	for (sink = PTR(a[0]); *sink; sink++)
		;
	format(PTR(a[1]), a + 3, (int)a[2]);
	*sink = 0;
	sink = 0;
	return a[0];
}
I64 hcl_PutChars(I64 *a)
{
	U64 v = a[0];

	for (; v; v >>= 8)
		put((int)v & 255);
	flush();
	return 0;
}
I64 hcl_GetChar(I64 *a) { (void)a; return in_char(); }
I64 hcl_GetStr(I64 *a)
{
	char *p = allocate(256);
	int n = 0, c;

	if (a[0])
		for (p[0] = 0; PTR(a[0])[n]; n++)
			put(PTR(a[0])[n]);
	flush();
	for (n = 0; (c = in_char()) > 0 && c != '\n'; )
		if (n < 255 && c != '\r')
			p[n++] = c;
	p[n] = 0;
	return (U32)(ADDRESS)p;
}

/* ---- strings and bytes ---- */
static int length(char *s) { char *p = s; while (*p) p++; return p - s; }
I64 hcl_StrLen(I64 *a) { return length(PTR(a[0])); }
I64 hcl_StrCpy(I64 *a) { char *d = PTR(a[0]), *s = PTR(a[1]); while ((*d++ = *s++)) ; return a[0]; }
I64 hcl_StrCat(I64 *a) { char *d = PTR(a[0]), *s = PTR(a[1]); d += length(d); while ((*d++ = *s++)) ; return a[0]; }
static int differ(U8 *p, U8 *q, int n, int fold, int text)
{
	int x, y;

	for (; n; n--, p++, q++) {
		x = *p;
		y = *q;
		if (fold) {
			if (x >= 'A' && x <= 'Z') x += 32;
			if (y >= 'A' && y <= 'Z') y += 32;
		}
		if (x != y)
			return x < y ? -1 : 1;
		if (text && !x)
			return 0;
	}
	return 0;
}
I64 hcl_StrCmp(I64 *a) { return differ((U8 *)PTR(a[0]), (U8 *)PTR(a[1]), -1, 0, 1); }
I64 hcl_StrICmp(I64 *a) { return differ((U8 *)PTR(a[0]), (U8 *)PTR(a[1]), -1, 1, 1); }
I64 hcl_StrNCmp(I64 *a) { return differ((U8 *)PTR(a[0]), (U8 *)PTR(a[1]), (int)a[2], 0, 1); }
I64 hcl_StrNew(I64 *a)
{
	char *s = PTR(a[0]), *d = allocate(length(s) + 1), *p = d;

	while ((*p++ = *s++))
		;
	return (U32)(ADDRESS)d;
}
I64 hcl_StrMatch(I64 *a)	/* where needle is in hay, or 0 */
{
	char *n = PTR(a[0]), *h = PTR(a[1]);
	int l = length(n);

	for (; *h; h++)
		if (!differ((U8 *)n, (U8 *)h, l, 0, 1) || !l)
			return (U32)(ADDRESS)h;
	return 0;
}
I64 hcl_Str2I64(I64 *a)
{
	char *s = PTR(a[0]);
	int neg = 0, radix = (int)a[1], d;
	U64 v = 0;

	while (*s == ' ')
		s++;
	if (*s == '-' || *s == '+')
		neg = *s++ == '-';
	if (*s == '0' && (s[1] | 32) == 'x')
		s += 2, radix = 16;
	for (; ; s++) {
		d = *s >= '0' && *s <= '9' ? *s - '0' : (*s | 32) >= 'a' && (*s | 32) <= 'z' ? (*s | 32) - 'a' + 10 : 99;
		if (d >= radix)
			break;
		v = v * radix + d;
	}
	return neg ? 0 - v : v;
}
I64 hcl_Str2F64(I64 *a) { return hc_strtod(PTR(a[0]), 0); }
I64 hcl_MemCpy(I64 *a)
{
	char *d = PTR(a[0]), *s = PTR(a[1]);
	int n = (int)a[2];

	while (n-- > 0)
		*d++ = *s++;
	return a[0];
}
I64 hcl_MemMove(I64 *a)
{
	char *d = PTR(a[0]), *s = PTR(a[1]);
	int n = (int)a[2];

	if (d <= s)
		return hcl_MemCpy(a);
	while (n-- > 0)
		d[n] = s[n];
	return a[0];
}
I64 hcl_MemSet(I64 *a)
{
	char *d = PTR(a[0]);
	int n = (int)a[2], c = (int)a[1];

	while (n-- > 0)
		*d++ = c;
	return a[0];
}
I64 hcl_MemCmp(I64 *a) { return differ((U8 *)PTR(a[0]), (U8 *)PTR(a[1]), (int)a[2], 0, 0); }
I64 hcl_ToUpper(I64 *a) { return a[0] >= 'a' && a[0] <= 'z' ? a[0] - 32 : a[0]; }
I64 hcl_ToLower(I64 *a) { return a[0] >= 'A' && a[0] <= 'Z' ? a[0] + 32 : a[0]; }

/* ---- numbers ---- */
I64 hcl_same(I64 *a) { return a[0]; }	/* ToI64 and ToF64: the prototype converts */
I64 hcl_ToBool(I64 *a) { return a[0] != 0; }
I64 hcl_AbsI64(I64 *a) { return a[0] < 0 ? -a[0] : a[0]; }
I64 hcl_SignI64(I64 *a) { return a[0] > 0 ? 1 : a[0] < 0 ? -1 : 0; }
I64 hcl_MinI64(I64 *a) { return a[0] < a[1] ? a[0] : a[1]; }
I64 hcl_MaxI64(I64 *a) { return a[0] > a[1] ? a[0] : a[1]; }
I64 hcl_MinU64(I64 *a) { return (U64)a[0] < (U64)a[1] ? a[0] : a[1]; }
I64 hcl_MaxU64(I64 *a) { return (U64)a[0] > (U64)a[1] ? a[0] : a[1]; }
I64 hcl_ClampI64(I64 *a) { return a[0] < a[1] ? a[1] : a[0] > a[2] ? a[2] : a[0]; }
I64 hcl_SqrI64(I64 *a) { return a[0] * a[0]; }
static int big_endian_byte(I64 *a, U8 **p)
{
	*p = (U8 *)PTR(a[0]) + (int)(a[1] >> 3);
	return 1 << ((int)a[1] & 7);
}
I64 hcl_Bt(I64 *a) { U8 *p; int m = big_endian_byte(a, &p); return (*p & m) != 0; }
I64 hcl_Bts(I64 *a) { U8 *p; int m = big_endian_byte(a, &p), r = (*p & m) != 0; *p |= m; return r; }
I64 hcl_Btr(I64 *a) { U8 *p; int m = big_endian_byte(a, &p), r = (*p & m) != 0; *p &= ~m; return r; }
I64 hcl_Btc(I64 *a) { U8 *p; int m = big_endian_byte(a, &p), r = (*p & m) != 0; *p ^= m; return r; }
I64 hcl_Bsf(I64 *a) { int i; for (i = 0; i < 64; i++) if ((U64)a[0] >> i & 1) return i; return -1; }
I64 hcl_Bsr(I64 *a) { int i; for (i = 63; i >= 0; i--) if ((U64)a[0] >> i & 1) return i; return -1; }
I64 hcl_BCnt(I64 *a) { U64 v = a[0]; int n = 0; for (; v; v &= v - 1) n++; return n; }
static U64 seed = 0x123456789ABCDEFLL;
static U64 random64(void)
{
	seed ^= seed << 13;
	seed ^= seed >> 7;
	seed ^= seed << 17;
	return seed;
}
I64 hcl_Seed(I64 *a) { seed = a[0] ? (U64)a[0] : 0x123456789ABCDEFLL; return 0; }
I64 hcl_RandU16(I64 *a) { (void)a; return random64() >> 48; }
I64 hcl_RandU32(I64 *a) { (void)a; return random64() >> 32; }
I64 hcl_RandI64(I64 *a) { (void)a; return random64(); }
I64 hcl_Rand(I64 *a) { (void)a; return hc_dsub((U64)1023 << 52 | random64() >> 12, (U64)1023 << 52); }

#define F(s) hc_strtod(s, 0)
#define NEGATIVE ((U64)1 << 63)
#define ONE ((U64)1023 << 52)
#define TWO ((U64)1024 << 52)
#define HALF ((U64)1022 << 52)
static U64 scale(U64 x, int n)	/* x * 2^n, n small */
{
	while (n > 1000) x = hc_dmul(x, (U64)2023 << 52), n -= 1000;
	while (n < -1000) x = hc_dmul(x, (U64)23 << 52), n += 1000;
	return hc_dmul(x, (U64)(U32)(1023 + n) << 52);
}
static U64 trunc_(U64 x)
{
	int e = ((int)(x >> 52) & 2047) - 1023;

	if (e < 0)
		return x & NEGATIVE;
	return e > 51 ? x : x & ~((((U64)1 << 52) - 1) >> e);
}
static U64 floor_(U64 x) { U64 t = trunc_(x); return hc_dlt(x, t) ? hc_dsub(t, ONE) : t; }
I64 hcl_Trunc(I64 *a) { return trunc_(a[0]); }
I64 hcl_Floor(I64 *a) { return floor_(a[0]); }
I64 hcl_Ceil(I64 *a) { return floor_(a[0] ^ NEGATIVE) ^ NEGATIVE; }
I64 hcl_Round(I64 *a) { return trunc_(hc_dadd(a[0], (a[0] & NEGATIVE) | (HALF - 1))); }
I64 hcl_Abs(I64 *a) { return a[0] & ~NEGATIVE; }
I64 hcl_Sign(I64 *a) { return a[0] << 1 ? (a[0] & NEGATIVE) | ONE : 0; }
I64 hcl_Min(I64 *a) { return hc_dlt(a[1], a[0]) ? a[1] : a[0]; }
I64 hcl_Max(I64 *a) { return hc_dlt(a[0], a[1]) ? a[1] : a[0]; }
I64 hcl_Sqr(I64 *a) { return hc_dmul(a[0], a[0]); }
I64 hcl_Sqrt(I64 *a)
{
	U64 x = a[0], m, r = 0, bit, rest;
	int e;

	if (!(x << 1))
		return x;
	if (x >> 63 || (x >> 52) == 2047)
		return x == (U64)2047 << 52 ? x : ((U64)4095 << 51);
	e = (int)(x >> 52);
	m = x & (((U64)1 << 52) - 1);
	if (e)
		m |= (U64)1 << 52;
	else
		for (e = 1; !(m >> 52); e--)
			m <<= 1;
	e -= 1023;
	if (e & 1)
		m <<= 1, e--;
	/* 54 bits of the root, one pair of zeros brought down at a time */
	rest = 0;
	for (bit = 0; (int)bit < 54; bit++) {
		int k = 52 - 2 * (int)bit;	/* pairs of m from its top (bits 53,52) */
		rest = rest << 2 | (k >= 0 ? m >> k & 3 : 0);
		r <<= 1;
		if (rest >= (r << 1 | 1)) {
			rest -= r << 1 | 1;
			r |= 1;
		}
	}
	r = (r + 1) >> 1;	/* never a tie */
	return ((U64)(U32)(e / 2 + 1022) << 52) + r;
}
static U64 series(U64 x, char *terms, U64 first)	/* first + x*(t1 + x*(...)): Horner from the last */
{
	char *p = terms, *e;
	U64 sum = 0;

	for (; *p; p = *e ? e + 1 : e)
		sum = hc_dadd(hc_dmul(sum, x), hc_strtod(p, &e));
	return hc_dadd(hc_dmul(sum, x), first);
}
static U64 sine(U64 r)
{
	U64 w = hc_dmul(r, r);

	return hc_dadd(r, hc_dmul(hc_dmul(r, w), series(w,
	    "2.8114572543455206e-15 -7.6471637318198164e-13 1.6059043836821613e-10 -2.5052108385441720e-8 2.7557319223985893e-6 -1.9841269841269841e-4 8.3333333333333333e-3",
	    F("-0.16666666666666666"))));
}
static U64 cosine(U64 r)
{
	U64 w = hc_dmul(r, r);

	return hc_dadd(ONE, hc_dmul(w, series(w,
	    "4.7794773323873853e-14 -1.1470745597729725e-11 2.0876756987868099e-9 -2.7557319223985888e-7 2.4801587301587302e-5 -1.3888888888888889e-3 4.1666666666666664e-2",
	    F("-0.5"))));
}
static U64 turn(U64 x, int quarter)
{
	U64 k = floor_(hc_dadd(hc_dmul(x, F("0.63661977236758134")), HALF)), r;

	r = hc_dsub(hc_dsub(x, hc_dmul(k, F("1.5707963267341256"))), hc_dmul(k, F("6.0771005065061922e-11")));
	quarter = (quarter + (int)hc_dtoi(k)) & 3;
	r = quarter & 1 ? cosine(r) : sine(r);
	return quarter & 2 ? r ^ NEGATIVE : r;
}
I64 hcl_Sin(I64 *a) { return turn(a[0], 0); }
I64 hcl_Cos(I64 *a) { return turn(a[0], 1); }
I64 hcl_Tan(I64 *a) { return hc_ddiv(turn(a[0], 0), turn(a[0], 1)); }
static U64 exponential(U64 x)
{
	U64 k, r;

	if (hc_dlt(F("709.8"), x))
		return (U64)2047 << 52;
	if (hc_dlt(x, F("-745.2")))
		return 0;
	k = floor_(hc_dadd(hc_dmul(x, F("1.4426950408889634")), HALF));
	r = hc_dsub(hc_dsub(x, hc_dmul(k, F("0.69314718036912382"))), hc_dmul(k, F("1.9082149292705877e-10")));
	r = series(r, "1.6059043836821613e-10 2.0876756987868099e-9 2.5052108385441720e-8 2.7557319223985888e-7 2.7557319223985893e-6 2.4801587301587302e-5 1.9841269841269841e-4 1.3888888888888889e-3 8.3333333333333333e-3 4.1666666666666664e-2 0.16666666666666666 0.5 1", ONE);
	return scale(r, (int)hc_dtoi(k));
}
static U64 logarithm(U64 x)
{
	int e = 0;
	U64 z, w;

	if (!(x << 1))
		return (U64)4095 << 52;
	if (x >> 63)
		return (U64)4095 << 51;
	if ((x >> 52) == 2047)
		return x;
	if (!(x >> 52))
		x = hc_dmul(x, (U64)1123 << 52), e = -100;
	e += (int)(x >> 52) - 1023;
	x = (x & (((U64)1 << 52) - 1)) | ONE;
	if (hc_dlt(F("1.4142135623730951"), x))
		x -= (U64)1 << 52, e++;
	z = hc_ddiv(hc_dsub(x, ONE), hc_dadd(x, ONE));
	w = hc_dmul(z, z);
	z = hc_dmul(z, series(w, "0.09523809523809523 0.10526315789473684 0.11764705882352941 0.13333333333333333 0.15384615384615385 0.18181818181818182 0.22222222222222222 0.2857142857142857 0.4 0.66666666666666666", TWO));
	return hc_dadd(z, hc_dmul(hc_itod(e), F("0.6931471805599453")));
}
I64 hcl_Exp(I64 *a) { return exponential(a[0]); }
I64 hcl_Ln(I64 *a) { return logarithm(a[0]); }
I64 hcl_Log2(I64 *a) { return hc_ddiv(logarithm(a[0]), F("0.6931471805599453")); }
I64 hcl_Log10(I64 *a) { return hc_ddiv(logarithm(a[0]), F("2.302585092994046")); }
I64 hcl_Pow(I64 *a)
{
	U64 x = a[0], y = a[1], r = ONE;
	int n, odd = 0;

	if (y == trunc_(y) && hc_dle(y & ~NEGATIVE, F("1024"))) {	/* whole powers by multiplying */
		n = (int)hc_dtoi(y & ~NEGATIVE);
		for (; n; n >>= 1, x = hc_dmul(x, x))
			if (n & 1)
				r = hc_dmul(r, x);
		return y >> 63 ? hc_ddiv(ONE, r) : r;
	}
	if (!(x << 1))
		return y >> 63 ? (U64)2047 << 52 : 0;
	if (x >> 63) {
		if (y != trunc_(y))
			return (U64)4095 << 51;
		odd = (int)hc_dtoi(y) & 1;
		x ^= NEGATIVE;
	}
	r = exponential(hc_dmul(y, logarithm(x)));
	return odd ? r ^ NEGATIVE : r;
}
I64 hcl_ATan(I64 *a)
{
	U64 x = a[0] & ~NEGATIVE, base = 0, s = a[0] & NEGATIVE;
	int i, inverse = hc_dlt(ONE, x);

	if (inverse)
		x = hc_ddiv(ONE, x);
	for (i = 0; i < 2; i++) {	/* half the angle, twice */
		I64 v = hc_dadd(ONE, hc_dmul(x, x));
		x = hc_ddiv(x, hc_dadd(ONE, hcl_Sqrt(&v)));
	}
	base = hc_dmul(x, x) ^ NEGATIVE;	/* x - x^3/3 + x^5/5 ... */
	x = hc_dmul(x, series(base, "4.3478260869565216e-2 4.7619047619047616e-2 5.2631578947368418e-2 5.8823529411764705e-2 6.6666666666666666e-2 7.6923076923076927e-2 9.0909090909090912e-2 0.1111111111111111 0.14285714285714285 0.2 0.33333333333333331", ONE));
	x = scale(x, 2);
	if (inverse)
		x = hc_dsub(F("1.5707963267948966"), x);
	return x | s;
}
I64 hcl_Sleep(I64 *a) { flush(); hc_sleep((int)a[0]); return 0; }
I64 hcl_tS(I64 *a) { (void)a; return hc_ddiv(hc_itod(hc_millis()), hc_itod(1000)); }
I64 hcl_Exit(I64 *a) { flush(); hc_exit((int)a[0]); return 0; }
