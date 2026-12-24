/* tree -> SH4.  A 64-bit value is in r0 (low) and r1 (high), a second operand in r2 and r3.
 * r4-r7 are scratch, r8-r13 hold the busiest locals, r14 is the frame.  Arguments are 8 bytes each on
 * the stack, the first lowest; the caller removes them. */
#include "hc.h"

U8 code_area[CODE_MAX + 32], data_area[DATA_MAX + 8];
U8 *code = code_area, *data = data_area;
int code_pos, data_pos;

/* rt_table starts with these */
enum { RT_DADD, RT_DSUB, RT_DMUL, RT_DDIV, RT_DMOD, RT_DLT, RT_DLE, RT_DEQ, RT_ITOD, RT_DTOI, RT_DIV, RT_DIVU, RT_MOD, RT_MODU,
	RT_SHL, RT_SHR, RT_SHRU, RT_DIV32, RT_MOD32, RT_TRY, RT_UNTRY, RT_UNDEFINED, RT_UTOD };

static struct { int pos, off; struct sym *sym; char at; } relocs[RELOC_MAX];
static int reloc_count;
static int mains[2000], main_count;
void hc_sync(U8 *from, U8 *to);
void hc_result(I64 v, int kind);

void put32(U8 *p, U32 v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
void data_room(int n)
{
	if (n < 0 || data_pos + n > DATA_MAX)
		error("no room for more data", 0);
}

/* ---- instructions ---- */
static int label_pos[LABEL_MAX], label_count;
static int br_at[BRANCH_MAX], br_count;
static short br_label[BRANCH_MAX];
static char br_kind[BRANCH_MAX], br_cond[BRANCH_MAX];
#define POOL_LITS 200
static struct { int off; struct sym *sym; char at; } lits[POOL_LITS];
static int lit_count;
static int use_at[400], use_count;
static short use_lit[400];
static int last_ins;		/* an instruction that may move into a delay slot, or -1 */

static void raw(int v)
{
	if (code_pos + 8 > CODE_MAX)
		error("no room for more code", 0);
	code[code_pos++] = v >> 8;
	code[code_pos++] = v;
	last_ins = -1;
}
static void put16(int at, int v) { code[at] = v >> 8; code[at + 1] = v; }
static int get16(int at) { return code[at] << 8 | code[at + 1]; }

static U32 place_of(struct sym *s, int at, int off)
{
	if (s) {
		at = s->kind == SBUILTIN ? AT_TEXT : s->at;
		off += s->kind == SBUILTIN ? s->thunk - 1 : s->off;
	}
	switch (at) {
	case AT_TEXT: return (U32)(unsigned long)code + off;
	case AT_DATA: return (U32)(unsigned long)data + off;
	case AT_RT: return (U32)(unsigned long)rt_table[off].address;
	case AT_NONE: return (U32)(unsigned long)rt_table[RT_UNDEFINED].address;
	}
	return off;
}
enum { AT_NUMBER = 9 };
static void flush_pool(int jump)
{
	int i, k, over = code_pos;

	if (!lit_count)
		return;
	if (jump) {
		raw(0);
		raw(9);
	}
	if (code_pos & 2)
		raw(9);
	for (i = 0; i < lit_count; i++) {
		for (k = 0; k < use_count; k++)
			if (use_lit[k] == i) {
				int d = (code_pos - ((use_at[k] & ~3) + 4)) >> 2;
				if (d > 255)
					error("compiler: literal too far", 0);
				put16(use_at[k], get16(use_at[k]) | d);
			}
		if (lits[i].at == AT_NUMBER)
			put32(code + code_pos, lits[i].off);
		else {
			put32(code + code_pos, jit ? place_of(lits[i].sym, lits[i].at, lits[i].off) : 0);
			if (!jit || (lits[i].sym && lits[i].sym->kind != SBUILTIN && lits[i].sym->at == AT_NONE)) {
				if (reloc_count == RELOC_MAX)
					error("too many references", 0);
				relocs[reloc_count].pos = code_pos;
				relocs[reloc_count].at = lits[i].at;
				relocs[reloc_count].off = lits[i].off;
				relocs[reloc_count++].sym = lits[i].sym;
			}
		}
		raw(get16(code_pos));
		raw(get16(code_pos));
	}
	if (jump)
		put16(over, 0xA000 | (((code_pos - over - 4) >> 1) & 4095));
	lit_count = use_count = 0;
}
static int pool_reach(void) { return use_count ? code_pos + 4 * lit_count - use_at[0] : 0; }
static void check_pool(int more)
{
	if (use_count && (pool_reach() + more > 940 || lit_count > POOL_LITS - 4 || use_count > 390))
		flush_pool(1);
}
static void ins(int v)
{
	check_pool(0);
	raw(v);
	last_ins = code_pos - 2;
}
static void rr(int op, int n, int m) { ins(op | n << 8 | m << 4); }
static void mov(int n, int m)
{
	if (n != m)
		rr(0x6003, n, m);
}
static void literal(int r, struct sym *sym, int at, int off)
{
	int i;

	check_pool(0);
	for (i = lit_count - 1; i >= 0; i--)
		if (lits[i].sym == sym && lits[i].at == at && lits[i].off == off)
			break;
	if (i < 0) {
		i = lit_count++;
		lits[i].sym = sym;
		lits[i].at = at;
		lits[i].off = off;
	}
	use_at[use_count] = code_pos;
	use_lit[use_count++] = i;
	raw(0xD000 | r << 8);
}
static void imm(int r, int v)
{
	if (v >= -128 && v <= 127)
		ins(0xE000 | r << 8 | (v & 255));
	else if (v > 127 && v <= 255) {
		ins(0xE000 | r << 8 | (v & 255));
		rr(0x600C, r, r);
	} else if (!(v & 255) && v >= -32768 && v < 32768) {
		ins(0xE000 | r << 8 | ((v >> 8) & 255));
		ins(0x4018 | r << 8);
	} else
		literal(r, 0, AT_NUMBER, v);
}
static void add_imm(int r, int v)	/* may use r7 */
{
	if (!v)
		return;
	if (v >= -128 && v <= 127)
		ins(0x7000 | r << 8 | (v & 255));
	else {
		imm(7, v);
		rr(0x300C, r, 7);
	}
}
static void push(int r) { rr(0x2006, 15, r); }
static void pop(int r) { rr(0x6006, r, 15); }

static int new_label(void)
{
	if (label_count == LABEL_MAX)
		error("function too long (labels)", 0);
	label_pos[label_count] = -1;
	return label_count++;
}
static void set_label(int l)
{
	label_pos[l] = code_pos;
	last_ins = -1;
}
/* fill the slot of a jump that needs register r from the instruction before it, or with a nop */
static int slot(int r)
{
	int v, top;

	if (last_ins != code_pos - 2)
		return 9;
	v = get16(last_ins);
	top = v >> 12;
	if (r >= 0 && ((v >> 8) & 15) == r)
		return 9;
	if (top == 13 || top == 9 || top == 12 || top == 8 || top == 10 || top == 11 || top == 15 || (top == 4 && r == -2) || (top == 0 && r == -2))
		return 9;
	if (r == 0 && (top == 8 || top == 12 || (top == 0 && (v & 15) > 9)))
		return 9;
	code_pos -= 2;
	return v;
}
static void jsr(int r)
{
	int v;

	check_pool(0);
	v = slot(r);
	raw(0x400B | r << 8);
	raw(v);
}
/* cond: -1 always, else the value of T that jumps */
static void branch(int cond, int label)
{
	int i = br_count, v;

	if (br_count == BRANCH_MAX)
		error("function too long (jumps)", 0);
	check_pool(10);
	br_label[i] = label;
	br_cond[i] = cond;
	br_count++;
	if (cond < 0) {
		v = slot(-1);
		br_at[i] = code_pos;
		if (br_kind[i] < 2) {
			raw(0xA000);
			raw(v);
		} else {
			if (v != 9)
				raw(v);
			br_at[i] = code_pos;
			raw(0x9701);
			raw(0x0723);
			raw(9);
			raw(0);
		}
		return;
	}
	br_at[i] = code_pos;
	if (!br_kind[i])
		raw(cond ? 0x8900 : 0x8B00);
	else if (br_kind[i] == 1) {
		raw((cond ? 0x8B00 : 0x8900) | 1);
		raw(0xA000);
		raw(9);
	} else {
		raw((cond ? 0x8B00 : 0x8900) | 3);
		raw(0x9701);
		raw(0x0723);
		raw(9);
		raw(0);
	}
}
/* set the distances; 0 if some jump has to become longer first */
static int fix_branches(void)
{
	int i, d, at, ok = 1, k;

	for (i = 0; i < br_count; i++) {
		k = br_kind[i];
		at = br_at[i] + (k && br_cond[i] >= 0 ? 2 : 0);
		d = label_pos[br_label[i]] - at;
		if (label_pos[br_label[i]] < 0)
			error("compiler: label", 0);
		if (k == 0 && br_cond[i] >= 0) {
			d = (d - 4) >> 1;
			if (d < -128 || d > 127)
				br_kind[i] = 1, ok = 0;
			else
				put16(at, (get16(at) & 0xFF00) | (d & 255));
		} else if (k < 2) {
			d = (d - 4) >> 1;
			if (d < -2048 || d > 2047)
				br_kind[i] = 2, ok = 0;
			else
				put16(at, 0xA000 | (d & 4095));
		} else {
			d = d - 6;
			if (d < -32768 || d > 32767)
				error("function too long", 0);
			put16(at + 6, d);
		}
	}
	return ok;
}

/* ---- values ---- */
static int frame_size, params_at;
void add_table(int at, int label, int from);

static struct node *strip(struct node *n)	/* same low 32 bits */
{
	while (n->op == N_CAST && (n->type->kind == KPTR || n->type->size >= 4))
		n = n->l;
	return n;
}
/* 1: the sign extension of its low word, 2: the zero extension, 3: both */
int fits(struct node *n)
{
	int a, b;

	switch (n->op) {
	case N_NUM:
		return (n->v == (I64)(int)n->v) | ((U64)n->v >> 32 == 0) << 1;
	case N_LT: case N_LE: case N_GT: case N_GE: case N_EQ: case N_NE:
	case N_LAND: case N_LOR: case N_LXOR: case N_NOT:
		return 3;
	case N_AND:
		a = fits(n->l);
		b = fits(n->r);
		return a == 3 || b == 3 ? 3 : a & b;
	case N_OR: case N_XOR:
		return fits(n->l) & fits(n->r);
	case N_SHR:
		return n->type->kind == KF64 ? 0 : fits(n->l) == 1 && n->flag ? 0 : fits(n->l);
	case N_DIV: case N_MOD:
		if (n->flag || n->r->op != N_NUM || n->r->v <= 0)
			return 0;
		return fits(n->l) & fits(n->r) & 1 ? 1 : 0;
	case N_COMMA:
		return fits(n->r);
	case N_STR: case N_ADDR_OF: case N_FUNC:
		return 2;
	case N_ADD: case N_SUB:
		if (n->flag == 4)
			return 1;
	}
	if (n->type->kind == KPTR)
		return 2;
	if (n->type->kind != KINT || n->type->size == 8)
		return 0;
	return n->type->uns ? n->type->size == 4 ? 2 : 3 : 1;
}
static int pure(struct node *n)
{
	return !n || (n->op != N_CALL && n->op != N_ASSIGN && pure(n->l) && pure(n->r));
}
static int in_register(struct node *n) { return n->op == N_LVAR && n->sym->reg >= 0; }
static int is_simple(struct node *n)
{
	n = strip(n);
	switch (n->op) {
	case N_NUM: case N_STR: case N_LVAR: case N_GVAR: case N_FUNC:
		return 1;
	case N_ADDR_OF:
		return n->l->op != N_DEREF;
	case N_DEREF:
		n = strip(n->l);
		return n->op == N_LVAR || n->op == N_GVAR;
	}
	return 0;
}
static void high_word(struct type *t, int lo, int hi)
{
	if (t->kind == KPTR || t->uns)
		imm(hi, 0);
	else {
		mov(hi, lo);
		ins(0x4000 | hi << 8);
		rr(0x300A, hi, hi);
	}
}
/* the high word of n's value, whose low word is there */
static void widen(struct node *n, int lo, int hi)
{
	if (fits(n) & 2)
		imm(hi, 0);
	else
		high_word(t_i32, lo, hi);
}
static void narrow_register(struct type *t, int r)
{
	if (t->kind == KINT && t->size < 4)
		rr((t->uns ? 0x600C : 0x600E) + (t->size == 2), r, r);
}
static void gen(struct node *n, int w);
static void load_simple(struct node *n, int lo, int hi, int w);
/* base register and distance of a variable or *p; keeps r0 and r1 if the address is simple, may use r */
static void place(struct node *n, int r, int *base, int *off)
{
	struct node *p;
	struct sym *s = n->sym;

	*off = n->off;
	if (n->op == N_LVAR) {
		*base = 14;
		*off += s->is_param ? params_at + s->off + (s->type->kind == KARR || s->type->size > 7 ? 0 : 8 - s->type->size) : s->off;
	} else if (n->op == N_GVAR) {
		*base = r;
		literal(r, s, 0, 0);
	} else {
		p = strip(n->l);
		if (in_register(p)) {
			*base = p->sym->reg;
			return;
		}
		if (is_simple(p))
			load_simple(p, r, 0, 1);
		else {
			gen(p, 1);
			mov(r, 0);
		}
		*base = r;
	}
}
static void lea(int r, int base, int off)
{
	if (off < -128 || off > 127) {
		if (r == base) {
			add_imm(r, off);
			return;
		}
		imm(r, off);
		rr(0x300C, r, base);
	} else {
		mov(r, base);
		add_imm(r, off);
	}
}
static void load(struct type *t, int base, int off, int lo, int hi, int w)
{
	int size = t->size;

	if (size == 8 && w == 1) {
		off += 4;
		size = 4;
	}
	if (size >= 4) {
		if (off < 0 || off + size - 4 > 60 || off & 3) {
			lea(7, base, off);
			base = 7;
			off = 0;
		}
		if (size == 8) {
			if (base == lo) {
				ins(0x5000 | hi << 8 | base << 4 | off >> 2);
				ins(0x5000 | lo << 8 | base << 4 | (off + 4) >> 2);
			} else {
				ins(0x5000 | lo << 8 | base << 4 | (off + 4) >> 2);
				ins(0x5000 | hi << 8 | base << 4 | off >> 2);
			}
			return;
		}
		ins(0x5000 | lo << 8 | base << 4 | off >> 2);
	} else {
		if (off && lo == 0 && off > 0 && off < 16 * size && !(off & (size - 1)))
			ins((size == 1 ? 0x8400 : 0x8500) | base << 4 | off / size);
		else {
			if (off) {
				lea(7, base, off);
				base = 7;
			}
			rr(size == 1 ? 0x6000 : 0x6001, lo, base);
		}
		if (t->uns)
			rr(size == 1 ? 0x600C : 0x600D, lo, lo);
	}
	if (w == 2)
		high_word(t, lo, hi);
}
static void store(struct type *t, int base, int off)	/* r0, r1 */
{
	int size = t->size;

	if (size >= 4) {
		if (off < 0 || off + size - 4 > 60 || off & 3) {
			lea(7, base, off);
			base = 7;
			off = 0;
		}
		if (size == 8) {
			ins(0x1000 | base << 8 | 1 << 4 | off >> 2);
			off += 4;
		}
		ins(0x1000 | base << 8 | off >> 2);
		return;
	}
	if (off > 0 && off < 16 * size && !(off & (size - 1))) {
		ins((size == 1 ? 0x8000 : 0x8100) | base << 4 | off / size);
		return;
	}
	if (off) {
		lea(7, base, off);
		base = 7;
	}
	rr(size == 1 ? 0x2000 : 0x2001, base, 0);
}
/* without touching anything but lo, hi and r7 */
static void load_simple(struct node *n, int lo, int hi, int w)
{
	int base, off;

	if (w == 1)
		n = strip(n);
	else if (n->op == N_CAST) {
		load_simple(n->l, lo, hi, 1);
		high_word(n->type->size == 8 ? t_u32 : n->type, lo, hi);
		return;
	}
	switch (n->op) {
	case N_NUM:
		imm(lo, (int)n->v);
		if (w == 2)
			imm(hi, (int)(n->v >> 32));
		return;
	case N_STR:
		literal(lo, 0, AT_DATA, (int)n->v);
		break;
	case N_FUNC:
		literal(lo, n->sym, 0, 0);
		break;
	case N_ADDR_OF:
		if (n->l->op == N_GVAR)
			literal(lo, n->l->sym, 0, n->l->off);
		else {
			place(n->l, lo, &base, &off);
			lea(lo, base, off);
		}
		break;
	default:
		if (in_register(n)) {
			mov(lo, n->sym->reg);
			if (w == 2) {
				if (n->type->size == 8)
					mov(hi, n->sym->reg + 1);
				else
					high_word(n->type, lo, hi);
			}
			return;
		}
		if (n->op == N_GVAR && (n->type->size < 4 || n->off + n->type->size > 64)) {
			literal(lo, n->sym, 0, n->off);
			load(n->type, lo, 0, lo, hi, w);
			return;
		}
		place(n, lo, &base, &off);
		load(n->type, base, off, lo, hi, w);
		return;
	}
	if (w == 2)
		imm(hi, 0);
}
/* loading a cast of an 8-byte value needs both words: not simple then */
static int simple_for(struct node *n, int w)
{
	return is_simple(n) && (w == 1 || n->op != N_CAST || n->type->size < 8 || fits(n->l) & 2) &&
	       (n->op != N_CAST || n->type->kind == KPTR || n->type->size == 4 || n->type->size == 8);
}
/* l in r0 (and r1), r in r2 (and r3) or in its own register, which *b tells */
static void operands(struct node *n, int w, int *a, int *b)
{
	struct node *l = n->l, *r = n->r;

	if (a)
		*a = 0;
	*b = 2;
	if (w == 1)
		l = strip(l), r = strip(r);
	if (simple_for(r, w)) {
		if (a && in_register(l) && (w == 1 || l->type->size == 8))
			*a = l->sym->reg;
		else
			gen(l, w);
		if (in_register(r) && (w == 1 || r->type->size == 8))
			*b = r->sym->reg;
		else
			load_simple(r, 2, 3, w);
		return;
	}
	if (simple_for(l, w) && pure(r)) {
		gen(r, w);
		mov(2, 0);
		if (w == 2)
			mov(3, 1);
		if (a && in_register(l) && (w == 1 || l->type->size == 8))
			*a = l->sym->reg;
		else
			load_simple(l, 0, 1, w);
		return;
	}
	gen(l, w);
	push(0);
	if (w == 2)
		push(1);
	gen(r, w);
	mov(2, 0);
	if (w == 2) {
		mov(3, 1);
		pop(1);
	}
	pop(0);
}
/* result: 0 as it is, 1 only the low word, 2 both words, in our order */
static void helper(int which, int swapped, int result)
{
	mov(4, swapped ? 3 : 1);
	mov(5, swapped ? 2 : 0);
	mov(6, swapped ? 1 : 3);
	check_pool(12);
	literal(swapped ? 3 : 0, 0, AT_RT, which);
	raw(0x400B | (swapped ? 0x300 : 0));
	raw(0x6703 | (swapped ? 0 : 0x20));
	if (result == 1)
		mov(0, 1);
	else if (result == 2) {
		mov(2, 0);
		mov(0, 1);
		mov(1, 2);
	}
}
static int log_op(int op) { return op == N_AND ? 0x2009 : op == N_OR ? 0x200B : 0x200A; }

/* T is set; the answer is yes if T equals the result */
static int compare(struct node *n)
{
	struct node *l = n->l, *r = n->r;
	int op = n->op, fl, fr, a, b, w, uns = n->flag, t, k;

	if (n->flag == 2) {
		operands(n, 2, 0, &b);
		if (b != 2) {
			mov(2, b);
			mov(3, b + 1);
		}
		if (op == N_GT || op == N_GE)
			helper(op == N_GT ? RT_DLT : RT_DLE, 1, 0);
		else
			helper(op == N_LT ? RT_DLT : op == N_LE ? RT_DLE : RT_DEQ, 0, 0);
		rr(0x2008, 0, 0);
		return op == N_NE;
	}
	fl = fits(l);
	fr = fits(r);
	w = 2;
	if (fl & fr & 1 && !(uns && (fl & fr) != 3))
		w = 1;
	else if (fl & fr & 2)
		w = uns = 1;
	if (r->op == N_NUM && !r->v && (op == N_EQ || op == N_NE)) {
		if (w == 1 || fl) {
			l = strip(l);
			if (in_register(l))
				a = l->sym->reg;
			else
				gen(l, 1), a = 0;
			rr(0x2008, a, a);
		} else {
			gen(l, 2);
			rr(0x200B, 0, 1);
			rr(0x2008, 0, 0);
		}
		return op == N_EQ;
	}
	if (r->op == N_NUM && !r->v && !uns) {
		if (w == 1 && in_register(l))
			a = l->sym->reg;
		else if (in_register(l) && l->type->size == 8 && (op == N_LT || op == N_GE))
			a = l->sym->reg + 1;
		else if (w == 1)
			gen(l, 1), a = 0;
		else if (op == N_LT || op == N_GE)
			gen(l, 2), a = 1;
		else
			goto general;
		ins((op == N_LT || op == N_GE ? 0x4011 : 0x4015) | a << 8);
		return op == N_GE || op == N_GT;
	}
	if (w == 1 && r->op == N_NUM && (op == N_EQ || op == N_NE) && (int)r->v >= -128 && (int)r->v <= 127) {
		gen(l, 1);
		ins(0x8800 | ((int)r->v & 255));
		return op == N_EQ;
	}
general:
	operands(n, w, &a, &b);
	if (op == N_EQ || op == N_NE) {
		if (w == 1)
			rr(0x3000, a, b);
		else {
			check_pool(10);
			rr(0x3000, a + 1, b + 1);
			raw(0x8B00);
			raw(0x3000 | a << 8 | b << 4);
		}
		return op == N_EQ;
	}
	t = 1;
	if (op == N_GT || op == N_LE) {	/* b < a */
		k = a;
		a = b;
		b = k;
		t = op == N_GT;
	} else
		t = op == N_LT;
	if (w == 1)
		rr(uns ? 0x3006 : 0x3007, b, a);
	else {
		check_pool(10);
		rr(0x3000, a + 1, b + 1);
		raw(0x8F01);
		raw((uns ? 0x3006 : 0x3007) | (b + 1) << 8 | (a + 1) << 4);
		raw(0x3006 | b << 8 | a << 4);
	}
	return t;
}
static int is_compare(struct node *n) { return n->op >= N_LT && n->op <= N_NE; }
/* T from the truth of n */
static int test(struct node *n)
{
	if (is_compare(n))
		return compare(n);
	if (n->op == N_NOT)
		return !test(n->l);
	if (fits(n)) {
		n = strip(n);
		if (in_register(n)) {
			rr(0x2008, n->sym->reg, n->sym->reg);
			return 0;
		}
		gen(n, 1);
	} else {
		gen(n, 2);
		if (n->type->kind == KF64)
			ins(0x4100);	/* the sign of -0.0 */
		rr(0x200B, 0, 1);
	}
	rr(0x2008, 0, 0);
	return 0;
}
/* to label if n is yes (or no) */
static void jump_if(struct node *n, int yes, int label)
{
	int skip;

	if (n->op == N_NOT) {
		jump_if(n->l, !yes, label);
		return;
	}
	if (n->op == N_NUM) {
		if ((n->v != 0) == yes)
			branch(-1, label);
		return;
	}
	if (n->op == N_LAND || n->op == N_LOR) {
		if ((n->op == N_LAND) == !yes) {
			jump_if(n->l, yes, label);
			jump_if(n->r, yes, label);
		} else {
			skip = new_label();
			jump_if(n->l, !yes, skip);
			jump_if(n->r, yes, label);
			set_label(skip);
		}
		return;
	}
	skip = test(n);
	branch(skip == yes, label);
}
static void truth_value(int yes, int w)
{
	ins(0x0029);
	if (!yes)
		ins(0xCA01);
	if (w == 2)
		imm(1, 0);
}
static void shift(struct node *n, int w)
{
	int c, left = n->op == N_SHL, uns = n->flag, b, f = fits(n->l), s;

	if (n->r->op != N_NUM) {
		operands(n, 2, 0, &b);
		if (b != 2) {
			mov(2, b);
			mov(3, b + 1);
		}
		helper(left ? RT_SHL : uns ? RT_SHRU : RT_SHR, 0, w);
		return;
	}
	c = (int)n->r->v & 63;
	if (!c) {
		gen(n->l, w);
		return;
	}
	if (left) {
		if (w == 1) {
			if (c > 31) {
				gen(n->l, 0);
				imm(0, 0);
				return;
			}
			gen(n->l, 1);
			if (c == 1)
				ins(0x4000);
			else if (c == 2 || c == 8 || c == 16)
				ins(c == 2 ? 0x4008 : c == 8 ? 0x4018 : 0x4028);
			else if (c == 3) {
				ins(0x4008);
				ins(0x4000);
			} else {
				imm(2, c);
				rr(0x400D, 0, 2);
			}
			return;
		}
		if (c > 31) {
			gen(n->l, 1);
			mov(1, 0);
			if (c > 32) {
				imm(2, c - 32);
				rr(0x400D, 1, 2);
			}
			imm(0, 0);
			return;
		}
		gen(n->l, 2);
		if (c == 1) {
			ins(0x4000);
			ins(0x4124);
			return;
		}
		mov(3, 0);
		imm(2, c);
		rr(0x400D, 1, 2);
		rr(0x400D, 0, 2);
		imm(2, c - 32);
		rr(0x400D, 3, 2);
		rr(0x200B, 1, 3);
		return;
	}
	s = uns || f & 2 ? 0x400D : 0x400C;
	if (f && !(uns && f == 1)) {	/* 32 bits are enough */
		gen(n->l, 1);
		if (c > 31) {
			if (f & 2)
				imm(0, 0);
			else {
				ins(0x4000);
				rr(0x300A, 0, 0);
			}
		} else if (c == 1)
			ins(s == 0x400D ? 0x4001 : 0x4021);
		else {
			imm(2, -c);
			rr(s, 0, 2);
		}
		if (w == 2)
			widen(n->l, 0, 1);
		return;
	}
	gen(n->l, 2);
	if (c > 31) {
		mov(0, 1);
		if (c > 32) {
			imm(2, 32 - c);
			rr(s, 0, 2);
		}
		if (w == 2) {
			if (uns)
				imm(1, 0);
			else {
				ins(0x4100);
				rr(0x300A, 1, 1);
			}
		}
		return;
	}
	mov(3, 1);
	imm(2, -c);
	rr(0x400D, 0, 2);
	if (w == 2)
		rr(s, 1, 2);
	imm(2, 32 - c);
	rr(0x400D, 3, 2);
	rr(0x200B, 0, 3);
}
static void arithmetic(struct node *n, int w)
{
	int b, op = n->op, fl, fr;

	if (n->flag == 2) {
		operands(n, 2, 0, &b);
		if (b != 2) {
			mov(2, b);
			mov(3, b + 1);
		}
		helper(op == N_ADD ? RT_DADD : op == N_SUB ? RT_DSUB : op == N_MUL ? RT_DMUL : op == N_DIV ? RT_DDIV : RT_DMOD, 0, w);
		return;
	}
	if (n->type->kind == KPTR && w == 2 && op <= N_SUB) {
		arithmetic(n, 1);
		imm(1, 0);
		return;
	}
	if (n->flag == 4 && w == 2) {
		arithmetic(n, 1);
		high_word(t_i32, 0, 1);
		return;
	}
	switch (op) {
	case N_ADD:
		if (w == 1 && n->r->op == N_NUM && (int)n->r->v >= -128 && (int)n->r->v <= 127) {
			gen(n->l, 1);
			add_imm(0, (int)n->r->v);
			return;
		}
	case N_SUB:
		operands(n, w, 0, &b);
		if (w == 1)
			rr(op == N_ADD ? 0x300C : 0x3008, 0, b);
		else {
			ins(8);
			rr(op == N_ADD ? 0x300E : 0x300A, 0, b);
			rr(op == N_ADD ? 0x300E : 0x300A, 1, b + 1);
		}
		return;
	case N_AND: case N_OR: case N_XOR:
		if (w == 2 && op == N_AND && (fits(n->r) == 3 || fits(n->l) == 3)) {
			arithmetic(n, 1);
			imm(1, 0);
			return;
		}
		if (w == 1 && n->r->op == N_NUM && (int)n->r->v >= 0 && (int)n->r->v <= 255) {
			gen(n->l, 1);
			ins((op == N_AND ? 0xC900 : op == N_OR ? 0xCB00 : 0xCA00) | (int)n->r->v);
			return;
		}
		operands(n, w, 0, &b);
		rr(log_op(op), 0, b);
		if (w == 2)
			rr(log_op(op), 1, b + 1);
		return;
	case N_MUL:
		fl = fits(n->l);
		fr = fits(n->r);
		if (w == 1) {
			operands(n, 1, 0, &b);
			rr(0x0007, 0, b);
			ins(0x001A);
		} else if (fl & fr) {
			operands(n, 1, 0, &b);
			rr(fl & fr & 1 ? 0x300D : 0x3005, 0, b);
			ins(0x001A);
			ins(0x010A);
		} else {
			operands(n, 2, 0, &b);
			rr(0x3005, 0, b);
			ins(0x041A);
			ins(0x050A);
			rr(0x0007, 1, b);
			ins(0x011A);
			rr(0x0007, 0, b + 1);
			ins(0x001A);
			rr(0x300C, 1, 0);
			rr(0x300C, 1, 5);
			mov(0, 4);
		}
		return;
	case N_DIV: case N_MOD:
		if (fits(n->l) & fits(n->r) & 1 && !n->flag && (w == 1 || fits(n))) {
			operands(n, 1, 0, &b);
			mov(4, 0);
			mov(5, b);
			literal(0, 0, AT_RT, op == N_DIV ? RT_DIV32 : RT_MOD32);
			jsr(0);
			if (w == 2)
				high_word(t_i32, 0, 1);
			return;
		}
		operands(n, 2, 0, &b);
		if (b != 2) {
			mov(2, b);
			mov(3, b + 1);
		}
		helper(op == N_DIV ? n->flag ? RT_DIVU : RT_DIV : n->flag ? RT_MODU : RT_MOD, 0, w);
		return;
	}
}
static int same_variable(struct node *a, struct node *b) { return a->op == N_LVAR && b->op == N_LVAR && a->sym == b->sym && a->off == b->off; }
static void assignment(struct node *n, int w)
{
	struct node *l = n->l, *r = n->r, *rs;
	struct type *t = l->type;
	int base, off, v = t->size == 8 ? 2 : 1, reg, b;

	if (in_register(l)) {
		reg = l->sym->reg;
		rs = r;
		if (rs->op == N_ADD && rs->flag != 2 && same_variable(l, rs->l) && simple_for(rs->r, v)) {
			/* x = x + y where it is */
			rs = rs->r;
			if (rs->op == N_NUM && v == 1 && (int)rs->v >= -128 && (int)rs->v <= 127)
				add_imm(reg, (int)rs->v);
			else if (rs->op == N_NUM && (int)rs->v == rs->v) {
				imm(2, (int)rs->v);
				if (v == 1)
					rr(0x300C, reg, 2);
				else {
					ins(8);
					rr(0x300E, reg, 2);
					raw(0xE200 | ((int)rs->v < 0 ? 255 : 0));
					rr(0x300E, reg + 1, 2);
				}
			} else {
				b = 2;
				if (in_register(rs) && (v == 1 || rs->type->size == 8))
					b = rs->sym->reg;
				else
					load_simple(rs, 2, 3, v);
				if (v == 1)
					rr(0x300C, reg, b);
				else {
					ins(8);
					rr(0x300E, reg, b);
					rr(0x300E, reg + 1, b + 1);
				}
			}
			narrow_register(t, reg);
			if (w)
				load_simple(l, 0, 1, w);
			return;
		}
		if (simple_for(r, v) && !w && !(t->kind == KINT && t->size < 4))
			load_simple(r, reg, reg + 1, v);
		else {
			gen(r, v);
			narrow_register(t, 0);
			mov(reg, 0);
			if (v == 2)
				mov(reg + 1, 1);
			else if (w == 2)
				high_word(t, 0, 1);
		}
		return;
	}
	if (is_simple(l)) {
		gen(r, v);
		place(l, 2, &base, &off);
	} else if (simple_for(r, v)) {
		place(l, 2, &base, &off);
		load_simple(r, 0, 1, v);
	} else {
		gen(l->l, 1);
		push(0);
		gen(r, v);
		pop(2);
		base = 2;
		off = l->off;
	}
	store(t, base, off);
	if (w) {
		narrow_register(t, 0);
		if (w == 2 && v == 1)
			high_word(t, 0, 1);
	}
}
static void push_arguments(struct node *a)
{
	if (!a)
		return;
	push_arguments(a->next);
	gen(a->r, 2);
	push(0);
	push(1);
}
static void gen(struct node *n, int w)
{
	int base, off, l1, l2, t;

	switch (n->op) {
	case N_COMMA:
		gen(n->l, 0);
		gen(n->r, w);
		return;
	case N_ASSIGN:
		assignment(n, w);
		return;
	case N_CALL:
		push_arguments(n->x);
		if (n->sym)
			literal(3, n->sym, 0, 0);
		else {
			gen(n->l, 1);
			mov(3, 0);
		}
		jsr(3);
		if (n->n)
			add_imm(15, 8 * n->n);
		return;
	}
	if (!w) {	/* only what it does counts */
		if (!pure(n)) {
			if (n->op == N_LAND || n->op == N_LOR) {
				l1 = new_label();
				jump_if(n->l, n->op == N_LOR, l1);
				gen(n->r, 0);
				set_label(l1);
			} else {
				if (n->l)
					gen(n->l, 0);
				if (n->r)
					gen(n->r, 0);
			}
		}
		return;
	}
	if (simple_for(n, w)) {
		load_simple(n, 0, 1, w);
		return;
	}
	switch (n->op) {
	case N_DEREF:
		place(n, 2, &base, &off);
		load(n->type, base, off, 0, 1, w);
		return;
	case N_ADDR_OF:
		place(n->l, 0, &base, &off);
		lea(0, base, off);
		if (w == 2)
			imm(1, 0);
		return;
	case N_CAST:
		if (n->type->size == 8) {
			gen(n->l, w);
			return;
		}
		gen(n->l, 1);
		narrow_register(n->type, 0);
		if (w == 2)
			high_word(n->type, 0, 1);
		return;
	case N_NEG:
		gen(n->l, n->flag == 2 ? 2 : w);
		if (n->flag == 2) {
			imm(2, 1);
			rr(0x6003, 3, 2);	/* flip bit 31 */
			ins(0x4305);
			rr(0x200A, 1, 3);
		} else if (w == 1)
			rr(0x600B, 0, 0);
		else {
			ins(8);
			rr(0x600A, 0, 0);
			rr(0x600A, 1, 1);
		}
		return;
	case N_BNOT:
		gen(n->l, w);
		rr(0x6007, 0, 0);
		if (w == 2)
			rr(0x6007, 1, 1);
		return;
	case N_I2F:
	case N_F2I:
		gen(n->l, 2);
		helper(n->op == N_I2F ? n->flag ? RT_UTOD : RT_ITOD : RT_DTOI, 0, w);
		return;
	case N_NOT:
	case N_LT: case N_LE: case N_GT: case N_GE: case N_EQ: case N_NE:
		if (n->op == N_NOT && (n->l->op == N_LAND || n->l->op == N_LOR))
			break;
		truth_value(test(n), w);
		return;
	case N_LXOR:
		truth_value(test(n->l), 1);
		push(0);
		truth_value(test(n->r), 1);
		pop(2);
		rr(0x200A, 0, 2);
		if (w == 2)
			imm(1, 0);
		return;
	case N_LAND: case N_LOR:
		break;
	case N_SHL: case N_SHR:
		shift(n, w);
		return;
	default:
		if (n->op >= N_ADD && n->op <= N_XOR) {
			arithmetic(n, w);
			return;
		}
		error("compiler: strange node", 0);
	}
	l1 = new_label();
	l2 = new_label();
	t = 0;
	jump_if(n, 0, l1);
	imm(0, 1);
	branch(-1, l2);
	set_label(l1);
	imm(0, t);
	set_label(l2);
	if (w == 2)
		imm(1, 0);
}

/* ---- statements ---- */
static struct node *last_return;	/* falls into the end */
static int return_label, break_label, continue_label, try_depth, break_tries, continue_tries;
#define GOTO_MAX 60
static struct { char *name; int label, set; } marks[GOTO_MAX];
static int mark_count;

static void untry(int count)
{
	if (count <= 0)
		return;
	push(0);
	push(1);
	while (count-- > 0) {
		literal(0, 0, AT_RT, RT_UNTRY);
		jsr(0);
	}
	pop(1);
	pop(0);
}
static int mark_label(char *name, int set)
{
	int i;

	for (i = 0; i < mark_count; i++)
		if (same(marks[i].name, name))
			break;
	if (i == mark_count) {
		if (i == GOTO_MAX)
			error("too many labels", 0);
		marks[i].name = name;
		marks[i].label = new_label();
		marks[i].set = 0;
		mark_count++;
	}
	if (set && marks[i].set)
		error("label defined twice: ", name);
	marks[i].set |= set;
	return marks[i].label;
}
/* the comparisons for the cases of a group; those of a group inside it go to its start: */
static void dispatch(struct node *cases, struct node *value, int group, int *parents, int *start, int otherwise)
{
	struct node *c, eq, zero;
	int n = 0, g, l, small = 1, k, table;
	I64 lo = 0, hi = 0;

	for (c = cases; c; c = c->next)
		if (c->op == S_CASE && !c->flag) {
			if (c->nested != group)
				small = 0;
			if (!n || c->v < lo)
				lo = c->v;
			if (!n || c->l->v > hi)
				hi = c->l->v;
			n++;
		}
	k = hi - lo < 1000 && hi >= lo ? (int)(hi - lo) + 1 : 0;
	if (small && n > 4 && k && k < 5 * n && k < 220) {	/* a table of distances */
		zero = *cases;
		zero.op = N_NUM;
		zero.type = t_i64;
		zero.v = -lo;
		eq = zero;
		eq.op = N_ADD;
		eq.flag = 0;
		eq.l = value;
		eq.r = &zero;
		gen(&eq, 2);
		rr(0x2008, 1, 1);
		branch(0, otherwise);
		imm(2, k - 1);
		rr(0x3006, 0, 2);
		branch(1, otherwise);
		check_pool(2 * k + 24);
		ins(0x4000);
		mov(1, 0);
		if (code_pos & 2)
			raw(9);
		raw(0xC702);		/* mova the table */
		raw(0x011D);		/* mov.w @(r0,r1),r1 */
		raw(0x0123);		/* braf r1 */
		raw(9);
		raw(9);
		raw(9);
		table = code_pos;
		for (g = 0; g < k; g++) {
			l = otherwise;
			for (c = cases; c; c = c->next)
				if (c->op == S_CASE && !c->flag && lo + g >= c->v && lo + g <= c->l->v) {
					l = c->n;
					break;
				}
			/* filled in by fix_tables() */
			add_table(code_pos, l, table - 4);
			raw(0);
		}
		return;
	}
	for (c = cases; c; c = c->next) {
		if (c->op != S_CASE || c->flag)
			continue;
		for (g = c->nested; g != group && g && parents[g] != group; g = parents[g])
			;
		if (g != group && !g)
			continue;
		l = c->nested == group ? c->n : start[g];
		zero = *c->l;
		zero.type = t_i64;
		zero.v = c->v;
		eq = zero;
		eq.op = N_EQ;
		eq.flag = 0;
		eq.l = value;
		eq.r = &zero;
		if (c->v == c->l->v)
			jump_if(&eq, 1, l);
		else {
			int skip = new_label();
			eq.op = N_LT;
			jump_if(&eq, 1, skip);
			eq.op = N_LE;
			eq.r = c->l;
			jump_if(&eq, 1, l);
			set_label(skip);
		}
	}
	branch(-1, otherwise);
}
static void statement(struct node *n);
static void switch_statement(struct node *n)
{
	int start[16], end[16], begun[16], parents[16], i, g, dflt, was = break_label, tries = break_tries;
	struct node *c;

	parents[0] = 0;
	for (i = 0; i <= n->n; i++) {
		start[i] = new_label();
		end[i] = new_label();
		begun[i] = 0;
	}
	begun[0] = 1;
	dflt = end[0];
	for (c = n->r; c; c = c->next) {
		if (c->op == S_CASE) {
			c->n = new_label();
			if (c->flag)
				dflt = c->n;
		} else if (c->op == S_SUB && c->flag)
			parents[c->nested] = c->n;
	}
	gen(n->l, 0);
	dispatch(n->r, n->x, 0, parents, start, dflt);
	break_label = end[0];
	break_tries = try_depth;
	g = 0;
	for (c = n->r; c; c = c->next) {
		if (c->op == S_SUB) {
			if (c->flag) {
				g = c->nested;
				set_label(start[g]);
				break_label = end[g];
			} else {
				if (!begun[g])
					error("start: without case", 0);
				set_label(end[g]);
				g = parents[g];
				break_label = end[g];
			}
		} else if (c->op == S_CASE) {
			if (g && !begun[g]) {
				begun[g] = 1;
				dispatch(n->r, n->x, g, parents, start, dflt);
			}
			set_label(c->n);
		} else
			statement(c);
	}
	set_label(end[0]);
	break_label = was;
	break_tries = tries;
}
static void statement(struct node *n)
{
	int l1, l2, l3, b, c, bt, ct, base, off;
	struct node *s;

	if (!n)
		return;
	switch (n->op) {
	case S_BLOCK:
		for (s = n->l; s; s = s->next)
			statement(s);
		return;
	case S_EXPR:
		gen(n->l, 0);
		return;
	case S_IF:
		l1 = new_label();
		jump_if(n->x, 0, l1);
		statement(n->l);
		if (n->r) {
			l2 = new_label();
			branch(-1, l2);
			set_label(l1);
			statement(n->r);
			set_label(l2);
		} else
			set_label(l1);
		return;
	case S_FOR:
	case S_DO:
		b = break_label;
		c = continue_label;
		bt = break_tries;
		ct = continue_tries;
		l1 = new_label();
		l2 = new_label();
		l3 = new_label();
		break_label = l2;
		continue_label = l3;
		break_tries = continue_tries = try_depth;
		if (n->op == S_FOR && n->x)
			jump_if(n->x, 0, l2);
		set_label(l1);
		statement(n->r);
		set_label(l3);
		if (n->l)
			statement(n->l);
		if (n->x)
			jump_if(n->x, 1, l1);	/* the test again at the end */
		else
			branch(-1, l1);
		set_label(l2);
		break_label = b;
		continue_label = c;
		break_tries = bt;
		continue_tries = ct;
		return;
	case S_RET:
		if (n->l)
			gen(n->l, 2);
		untry(try_depth);
		if (n != last_return)
			branch(-1, return_label);
		return;
	case S_BREAK:
	case S_CONT:
		b = n->op == S_BREAK ? break_label : continue_label;
		if (b < 0)
			error("break or continue outside of a loop", 0);
		untry(try_depth - (n->op == S_BREAK ? break_tries : continue_tries));
		branch(-1, b);
		return;
	case S_GOTO:
		branch(-1, mark_label((char *)n->sym, 0));
		return;
	case S_LABEL:
		set_label(mark_label((char *)n->sym, 1));
		return;
	case S_SWITCH:
		switch_statement(n);
		return;
	case S_TRY:
		l1 = new_label();
		l2 = new_label();
		base = 14;
		off = n->sym->off;
		lea(4, base, off);
		literal(0, 0, AT_RT, RT_TRY);
		jsr(0);
		rr(0x2008, 0, 0);
		branch(0, l1);
		try_depth++;
		statement(n->l);
		untry(1);
		try_depth--;
		branch(-1, l2);
		set_label(l1);
		statement(n->r);
		set_label(l2);
		return;
	}
	error("compiler: strange statement", 0);
}

/* ---- functions ---- */
static struct { int at, from; short label; } tables[1000];
static int table_count;
void add_table(int at, int label, int from)
{
	if (table_count == 1000)
		error("switch too large", 0);
	tables[table_count].at = at;
	tables[table_count].from = from;
	tables[table_count++].label = label;
}
/* registers for the scalars used most, places in the frame for the rest */
static int allocate(struct function *f)
{
	int next_reg = 8, best, size, pass;
	struct sym *s, *b;

	for (s = f->locals; s; s = s->next)
		s->reg = -1;
	while (!f->has_try && next_reg < 14) {
		b = 0;
		best = 2;
		for (s = f->locals; s; s = s->next)
			if (s->reg < 0 && !s->taken && s->type->kind != KARR && s->type->kind != KCLASS && s->weight > best &&
			    next_reg + (s->type->size == 8) < 14) {
				b = s;
				best = s->weight;
			}
		if (!b)
			break;
		b->reg = next_reg;
		next_reg += b->type->size == 8 ? 2 : 1;
	}
	size = 0;
	for (pass = 0; pass < 2; pass++)	/* small ones within reach */
		for (s = f->locals; s; s = s->next)
			if (s->reg < 0 && !s->is_param && (s->type->size > 8) == pass) {
				if (s->type->size > 100000)
					error("local variable too large: ", s->name);
				s->off = size;
				size = (size + s->type->size + 3) & ~3;
			}
	frame_size = size;
	return next_reg;
}
int gen_function(struct function *f)
{
	int regs, r, start, relocs_were = reloc_count, i, base, off;
	struct sym *s;

	while (code_pos & 3)
		raw(9);
	start = code_pos;
	regs = allocate(f);
	for (last_return = f->body; last_return && last_return->op == S_BLOCK && last_return->l; )
		for (last_return = last_return->l; last_return->next; last_return = last_return->next)
			;
	for (i = 0; i < BRANCH_MAX; i++)
		br_kind[i] = 0;
	do {
		code_pos = start;
		reloc_count = relocs_were;
		label_count = br_count = lit_count = use_count = table_count = mark_count = 0;
		try_depth = 0;
		last_ins = -1;
		break_label = continue_label = -1;
		return_label = new_label();
		push(14);
		for (r = 8; r < regs; r++)
			push(r);
		ins(0x4F22);
		params_at = frame_size + 4 * (regs - 8) + 8;
		if (frame_size > 128 && frame_size < 100000) {
			imm(7, frame_size);
			rr(0x3008, 15, 7);
		} else
			add_imm(15, -frame_size);
		mov(14, 15);
		for (s = f->locals; s; s = s->next)
			if (s->is_param && s->reg >= 0) {
				off = params_at + s->off + (s->type->size == 8 ? 0 : 8 - s->type->size);
				base = 14;
				if (s->type->size < 4) {
					load(s->type, base, off, 0, 1, 1);
					mov(s->reg, 0);
				} else
					load(s->type, base, off, s->reg, s->reg + 1, s->type->size == 8 ? 2 : 1);
			}
		statement(f->body);
		set_label(return_label);
		add_imm(14, frame_size);
		mov(15, 14);
		ins(0x4F26);
		for (r = regs - 1; r >= 8; r--)
			pop(r);
		check_pool(10);
		raw(0x000B);
		raw(0x6EF6);
		flush_pool(0);
		for (i = 0; i < mark_count; i++)
			if (!marks[i].set)
				error("no such label: ", marks[i].name);
	} while (!fix_branches());
	for (i = 0; i < table_count; i++)
		put16(tables[i].at, label_pos[tables[i].label] - tables[i].from);
	return start;
}
/* a builtin gets its arguments as the address of the first one */
int builtin_code(struct sym *s)
{
	if (s->thunk)
		return s->thunk - 1;
	while (code_pos & 3)
		raw(9);
	s->thunk = code_pos + 1;
	raw(0xD004);		/* mov.l address,r0 */
	raw(0x4F22);		/* sts.l pr,@-r15 */
	raw(0x64F3);		/* mov r15,r4 */
	raw(0x400B);		/* jsr @r0 */
	raw(0x7404);		/* add #4,r4 */
	raw(0x6203);		/* high word first in C: turn them */
	raw(0x6013);
	raw(0x4F26);
	raw(0x000B);
	raw(0x6123);
	put32(code + code_pos, jit ? (U32)(unsigned long)rt_table[s->off].address : 0);
	if (!jit) {
		if (reloc_count == RELOC_MAX)
			error("too many references", 0);
		relocs[reloc_count].pos = code_pos;
		relocs[reloc_count].at = AT_RT;
		relocs[reloc_count].off = s->off;
		relocs[reloc_count++].sym = 0;
	}
	raw(get16(code_pos));
	raw(get16(code_pos));
	return s->thunk - 1;
}
void resolve(struct sym *s)
{
	int i, k = 0;

	if (!jit)
		return;
	for (i = 0; i < reloc_count; i++) {
		if (relocs[i].sym == s)
			put32(code + relocs[i].pos, place_of(s, 0, relocs[i].off));
		else
			relocs[k++] = relocs[i];
	}
	reloc_count = k;
	hc_sync(code, code + code_pos);
}
void run_code(int start, int ends)
{
	(void)ends;
	if (!jit) {
		if (main_count == 2000)
			error("too many statements outside of functions", 0);
		mains[main_count++] = start;
		return;
	}
#ifdef __SH4CC__
	{
		I64 (*f)(void) = (I64 (*)(void))(code + start);
		I64 v;
		int end = code_pos;

		hc_sync(code + start, code + end);
		code_pos = start;	/* its code is used once; what it defines comes after */
		while (reloc_count && relocs[reloc_count - 1].pos >= start)
			reloc_count--;
		v = f();
		if (top_kind)
			hc_result((I64)((U64)v << 32 | (U64)v >> 32), top_kind);
	}
#endif
}

#ifndef HC_NET
/* ---- the object for shlink ---- */
int open(char *path, int flags, int mode);
int write(int fd, void *p, int n);
int close(int fd);
static int out_fd, out_bad, out_fill, out_at;
static U8 out_buffer[1024];
static void out_flush(void)
{
	if (out_fill && write(out_fd, out_buffer, out_fill) != out_fill)
		out_bad = 1;
	out_fill = 0;
}
static void byte(int v)
{
	out_buffer[out_fill++] = v;
	out_at++;
	if (out_fill == 1024)
		out_flush();
}
static void half(int v) { byte(v >> 8); byte(v); }
static void word(U32 v) { half(v >> 16); half(v); }
static void name(char *s)
{
	do
		byte(*s);
	while (*s++);
}
static int length(char *s)
{
	int n = 0;

	while (s[n])
		n++;
	return n + 1;
}
static void section(int nm, int type, int flags, int at, int size, int link, int info, int align, int entry)
{
	word(nm); word(type); word(flags); word(0); word(at); word(size); word(link); word(info); word(align); word(entry);
}
int write_object(char *path)
{
	static char *sections[] = { "", ".text", ".data", ".rela.text", ".symtab", ".strtab", ".shstrtab" };
	static int number_of[200];
	int i, start, count = 0, names, strings, at[7], s, off;
	struct sym *y;

	/* _hc_main: every statement outside of functions in turn */
	while (code_pos & 3)
		raw(9);
	start = code_pos;
	lit_count = use_count = 0;
	ins(0x4F22);
	for (i = 0; i < main_count; i++) {
		literal(0, 0, AT_TEXT, mains[i]);
		jsr(0);
	}
	check_pool(10);
	raw(0x4F26);
	raw(0x000B);
	raw(9);
	flush_pool(0);
	for (i = 0; i < reloc_count; i++) {
		y = relocs[i].sym;
		if (y) {
			if (y->kind == SBUILTIN) {
				relocs[i].at = AT_TEXT;
				relocs[i].off += y->thunk - 1;
			} else {
				if (y->at == AT_NONE)
					error("not defined: ", y->name);
				relocs[i].at = y->at;
				relocs[i].off += y->off;
			}
		}
	}
	names = 1 + length("_hc_main");
	for (i = 0; rt_table[i].name; i++)
		number_of[i] = 0;
	for (i = 0; i < reloc_count; i++)
		if (relocs[i].at == AT_RT && !number_of[relocs[i].off])
			number_of[relocs[i].off] = 1;
	for (i = 0; rt_table[i].name; i++)
		if (number_of[i]) {
			number_of[i] = 4 + count++;
			names += length(rt_table[i].name) + 1;
		}
	for (strings = i = 0; i < 7; i++)
		strings += length(sections[i]);
	out_fd = open(path, 577, 420);	/* write, create, truncate */
	if (out_fd < 0)
		return 0;
	out_bad = out_fill = out_at = 0;
	while (data_pos & 3)
		data[data_pos++] = 0;
	at[1] = 52;
	at[2] = at[1] + code_pos;
	at[3] = at[2] + data_pos;
	at[4] = at[3] + 12 * reloc_count;
	at[5] = at[4] + 16 * (4 + count);
	at[6] = at[5] + names;
	word(0x7F454C46); word(0x01020100); word(0); word(0);
	half(1); half(42); word(1); word(0); word(0); word((at[6] + strings + 3) & ~3); word(4);
	half(52); half(0); half(0); half(40); half(7); half(6);
	for (i = 0; i < code_pos; i++)
		byte(code[i]);
	for (i = 0; i < data_pos; i++)
		byte(data[i]);
	for (i = 0; i < reloc_count; i++) {
		s = relocs[i].at == AT_TEXT ? 1 : relocs[i].at == AT_DATA ? 2 : number_of[relocs[i].off];
		off = relocs[i].at == AT_RT ? 0 : relocs[i].off;
		word(relocs[i].pos); word(s << 8 | 1); word(off);
	}
	for (i = 0; i < 4; i++)
		word(0);
	word(0); word(0); word(0); byte(3); byte(0); half(1);
	word(0); word(0); word(0); byte(3); byte(0); half(2);
	word(1); word(start); word(code_pos - start); byte(0x12); byte(0); half(1);
	off = 1 + length("_hc_main");
	for (i = 0; rt_table[i].name; i++)
		if (number_of[i]) {
			word(off); word(0); word(0); byte(0x10); byte(0); half(0);
			off += length(rt_table[i].name) + 1;
		}
	byte(0);
	name("_hc_main");
	for (i = 0; rt_table[i].name; i++)
		if (number_of[i]) {
			byte('_');
			name(rt_table[i].name);
		}
	for (i = 0; i < 7; i++)
		name(sections[i]);
	while (out_at & 3)
		byte(0);
	for (off = i = 0; i < 7; off += length(sections[i++]))
		switch (i) {
		case 0: section(0, 0, 0, 0, 0, 0, 0, 0, 0); break;
		case 1: section(off, 1, 6, at[1], code_pos, 0, 0, 4, 0); break;
		case 2: section(off, 1, 3, at[2], data_pos, 0, 0, 4, 0); break;
		case 3: section(off, 4, 64, at[3], 12 * reloc_count, 4, 1, 4, 12); break;
		case 4: section(off, 2, 0, at[4], 16 * (4 + count), 5, 3, 4, 16); break;
		case 5: section(off, 3, 0, at[5], names, 0, 0, 1, 0); break;
		case 6: section(off, 3, 0, at[6], strings, 0, 0, 1, 0); break;
		}
	out_flush();
	return close(out_fd) >= 0 && !out_bad;
}
#endif
