/* the compiler's outside: files, the prompt, errors, answers, Uf() */
#include "hc.h"

typedef unsigned long ADDRESS;
char *text_space(int *room);
int pool_used(void);
int nodes_peak(void);
int syms_used(void);
int hc_heap_used(void);
void parse_reset(void);
void hc_no_handlers(void);
int hc_save(U32 *b);
void hc_restore(U32 *b, int value);
char *hc_prompt(int more);			/* a typed line, or 0; from the outside */
int hc_load(char *path, char *to, int room);	/* bytes, or -1 */
void hc_leave(int status);
static U32 home[10];
static int home_set;

void say(char *s)
{
	int n = 0;

	while (s[n])
		n++;
	out_text(s, n);
}
void say_number(int n)
{
	char b[12], *p = b + 11;

	*p = 0;
	do
		*--p = '0' + n % 10;
	while (n /= 10);
	say(p);
}
char *hc_line(int more) { return hc_prompt(more); }
char *hc_read_file(char *path, int *size)
{
	int room;
	char *p = text_space(&room);
	int n = hc_load(path, p, room - 1);

	if (n < 0)
		return 0;
	if (n >= room - 1)
		error("file too large: ", path);
	p[n] = 0;
	*size = n;
	return p;
}
static void again(void)
{
	if (repl && home_set)
		hc_restore(home, 1);
	hc_leave(1);
}
void hc_error(char *where, int line, char *msg, char *what)
{
	say("ERROR: ");
	if (where && *where) {
		say(where);
		say(",");
		say_number(line);
		say(": ");
	}
	say(msg);
	if (what)
		say(what);
	say("\n");
	again();
}
void hc_uncaught(I64 v)
{
	char b[9];
	int i;

	for (i = 0; i < 8 && (U32)(v >> (8 * i)) & 255; i++)
		b[i] = (char)(v >> (8 * i));
	b[i] = 0;
	say("Except:'");
	say(b);
	say("'\n");
	again();
}
void hc_exit(int status) { hc_leave(status); }
/* "ans" after an expression */
I64 hcl_Print(I64 *a);
void hc_result(I64 v, int kind)
{
	I64 a[4];

	a[0] = (U32)(ADDRESS)(kind == 2 ? "ans=%.9g\n" : kind == 3 ? "ans=0x%08X\n" : "ans=0x%08X=%d\n");
	a[1] = 1 + (kind == 1);
	a[2] = a[3] = v;
	hcl_Print(a);
}

/* ---- Uf(): unassemble a function ---- */
static struct { unsigned short op, mask; char *text; } known[] = {
	{ 0x000B, 0xFFFF, "RTS" }, { 0x0009, 0xFFFF, "NOP" }, { 0x0008, 0xFFFF, "CLRT" }, { 0x0029, 0xF0FF, "MOVT  n" },
	{ 0x0023, 0xF0FF, "BRAF  n" }, { 0x001A, 0xF0FF, "STS   MACL,n" }, { 0x000A, 0xF0FF, "STS   MACH,n" }, { 0x0007, 0xF00F, "MUL.L m,n" },
	{ 0x000D, 0xF00F, "MOV.W @(R0,m),n" }, { 0x2009, 0xF00F, "AND   m,n" }, { 0x200A, 0xF00F, "XOR   m,n" }, { 0x200B, 0xF00F, "OR    m,n" },
	{ 0x2008, 0xF00F, "TST   m,n" }, { 0x2000, 0xF00F, "MOV.B m,@n" }, { 0x2001, 0xF00F, "MOV.W m,@n" }, { 0x2006, 0xF00F, "MOV.L m,@-n" },
	{ 0x3000, 0xF00F, "CMP/EQ m,n" }, { 0x3006, 0xF00F, "CMP/HI m,n" }, { 0x3007, 0xF00F, "CMP/GT m,n" }, { 0x3005, 0xF00F, "DMULU.L m,n" },
	{ 0x300D, 0xF00F, "DMULS.L m,n" }, { 0x3008, 0xF00F, "SUB   m,n" }, { 0x300A, 0xF00F, "SUBC  m,n" }, { 0x300C, 0xF00F, "ADD   m,n" },
	{ 0x300E, 0xF00F, "ADDC  m,n" }, { 0x4000, 0xF0FF, "SHLL  n" }, { 0x4001, 0xF0FF, "SHLR  n" }, { 0x4021, 0xF0FF, "SHAR  n" },
	{ 0x4024, 0xF0FF, "ROTCL n" }, { 0x4005, 0xF0FF, "ROTR  n" }, { 0x4008, 0xF0FF, "SHLL2 n" }, { 0x4018, 0xF0FF, "SHLL8 n" }, { 0x4028, 0xF0FF, "SHLL16 n" },
	{ 0x4011, 0xF0FF, "CMP/PZ n" }, { 0x4015, 0xF0FF, "CMP/PL n" }, { 0x4022, 0xF0FF, "STS.L PR,@-n" }, { 0x4026, 0xF0FF, "LDS.L @n+,PR" },
	{ 0x400B, 0xF0FF, "JSR   @n" }, { 0x400C, 0xF00F, "SHAD  m,n" }, { 0x400D, 0xF00F, "SHLD  m,n" }, { 0x6000, 0xF00F, "MOV.B @m,n" },
	{ 0x6001, 0xF00F, "MOV.W @m,n" }, { 0x6003, 0xF00F, "MOV   m,n" }, { 0x6006, 0xF00F, "MOV.L @m+,n" }, { 0x6007, 0xF00F, "NOT   m,n" },
	{ 0x600A, 0xF00F, "NEGC  m,n" }, { 0x600B, 0xF00F, "NEG   m,n" }, { 0x600C, 0xF00F, "EXTU.B m,n" }, { 0x600D, 0xF00F, "EXTU.W m,n" },
	{ 0x600E, 0xF00F, "EXTS.B m,n" }, { 0x600F, 0xF00F, "EXTS.W m,n" }, { 0x7000, 0xF000, "ADD   #i,n" }, { 0xE000, 0xF000, "MOV   #i,n" },
	{ 0x8800, 0xFF00, "CMP/EQ #i,R0" }, { 0xC800, 0xFF00, "TST   #u,R0" }, { 0xC900, 0xFF00, "AND   #u,R0" }, { 0xCA00, 0xFF00, "XOR   #u,R0" },
	{ 0xCB00, 0xFF00, "OR    #u,R0" }, { 0x8000, 0xFF00, "MOV.B R0,@(1,m)" }, { 0x8100, 0xFF00, "MOV.W R0,@(2,m)" }, { 0x8400, 0xFF00, "MOV.B @(1,m),R0" },
	{ 0x8500, 0xFF00, "MOV.W @(2,m),R0" }, { 0x1000, 0xF000, "MOV.L m,@(4,n)" }, { 0x5000, 0xF000, "MOV.L @(4,m),n" }, { 0x8900, 0xFF00, "BT    b" },
	{ 0x8B00, 0xFF00, "BF    b" }, { 0x8D00, 0xFF00, "BT/S  b" }, { 0x8F00, 0xFF00, "BF/S  b" }, { 0xA000, 0xF000, "BRA   j" }, { 0xD000, 0xF000, "MOV.L [l],n" },
	{ 0xC700, 0xFF00, "MOVA  [l],R0" }, { 0x9000, 0xF000, "MOV.W [w],n" }, { 0, 0, 0 }
};
static void hex(U32 v, int n) { char b[9]; int i; for (i = 0; i < n; i++) b[i] = "0123456789ABCDEF"[v >> (4 * (n - 1 - i)) & 15]; b[n] = 0; say(b); }
static void signed_number(int v) { if (v < 0) { say("-"); v = -v; } say_number(v); }
static void unassemble(int at, U32 base)
{
	int v = code[at] << 8 | code[at + 1], i, n = v >> 8 & 15, m = v >> 4 & 15, d;
	char *s, one[2];

	hex(base + at, 8);
	say(" ");
	hex(v, 4);
	say("  ");
	for (i = 0; known[i].text; i++)
		if ((v & known[i].mask) == known[i].op)
			break;
	s = known[i].text;
	if (!s) {
		say(".DATA\n");
		return;
	}
	one[1] = 0;
	for (; *s; s++)
		switch (*s) {
		case 'n': case 'm': say("R"); say_number(*s == 'n' ? n : m); break;
		case 'i': signed_number((int)(signed char)v); break;
		case 'u': say_number(v & 255); break;
		case '1': case '2': case '4':
			if (s[-1] != '(') {
				one[0] = *s;
				say(one);
				break;
			}
			say_number((v & 15) * (*s - '0'));
			break;
		case 'b': hex(base + at + 4 + 2 * (int)(signed char)v, 8); break;
		case 'j': hex(base + at + 4 + 2 * (((v & 4095) ^ 2048) - 2048), 8); break;
		case 'l':
			d = (at & ~3) + 4 + 4 * (v & 255);
			say("0x");
			hex((U32)code[d] << 24 | (U32)code[d + 1] << 16 | (U32)code[d + 2] << 8 | code[d + 3], 8);
			break;
		case 'w': hex(base + at + 4 + 2 * (v & 255), 8); break;
		default: one[0] = *s; say(one);
		}
	say("\n");
}
I64 hcl_Uf(I64 *a)
{
	struct sym *s = find_global((char *)(ADDRESS)(U32)a[0]);
	int at;

	if (!s || (s->kind != SFUNC && s->kind != SBUILTIN) || (s->kind == SFUNC && !s->defined)) {
		say("no such function\n");
		return 0;
	}
	at = s->kind == SBUILTIN ? builtin_code(s) : s->off;
	for (; at < CODE_MAX; at += 2) {
		unassemble(at, (U32)(ADDRESS)code);
		if (code[at] == 0 && code[at + 1] == 11) {
			unassemble(at + 2, (U32)(ADDRESS)code);
			break;
		}
	}
	return 0;
}
void list_names(void (*show)(struct sym *));
static void show(struct sym *s)
{
	say(s->kind == SFUNC ? "Fun    " : s->kind == SCLASS ? "Class  " : s->kind == SDEFINE ? "Define " : "Var    ");
	if (s->kind == SFUNC || s->kind == SGLOBAL) {
		hex((U32)(ADDRESS)(s->at == AT_TEXT ? code : data) + s->off, 8);
		say(" ");
	}
	say(s->name);
	say("\n");
}
I64 hcl_Who(I64 *a) { (void)a; list_names(show); return 0; }
static void usage(char *what, int n, int of)
{
	say(what);
	say_number(n);
	say(" of ");
	say_number(of);
	say("\n");
}
I64 hcl_MemRep(I64 *a)
{
	(void)a;
	usage("code    ", code_pos, CODE_MAX);
	usage("data    ", data_pos, DATA_MAX);
	usage("names   ", pool_used(), POOL_MAX);
	usage("symbols ", syms_used(), SYM_MAX);
	usage("nodes   ", nodes_peak(), NODE_MAX);
	usage("heap    ", hc_heap_used(), HEAP_MAX);
	return 0;
}

/* file: run it (or compile it for write_object); then the prompt if there is one */
int hc_compile(char *file, int prompt)
{
	char *p;
	int n;
	static int keep_code;	/* survives hc_restore() */

	parse_init();
	if (file) {
		p = hc_read_file(file, &n);
		if (!p) {
			say("cannot read ");
			say(file);
			say("\n");
			return 1;
		}
		repl = 0;
		lex_text_used(n + 1);
		lex_push(p, file, 1);
		while (parse_top())
			;
	}
	if (!prompt)
		return 0;
	repl = 1;
	lex_reset();
	tok = 0;
#ifdef __SH4CC__
	keep_code = 0;
	home_set = 1;
	if (hc_save(home)) {	/* an error or an exception came back here */
		if (code_pos > keep_code)
			code_pos = keep_code;
		hc_no_handlers();
		parse_reset();
		lex_reset();
		tok = 0;
	}
	for (;;) {
		keep_code = code_pos;
		if (!parse_top())
			break;
		lex_forget();
	}
#endif
	(void)keep_code;
	return 0;
}
