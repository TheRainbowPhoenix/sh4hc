/* declarations, statements and expressions into a tree */
#include "hc.h"

struct type *t_u0, *t_i8, *t_u8, *t_i16, *t_u16, *t_i32, *t_u32, *t_i64, *t_u64, *t_f64, *t_bool, *t_str;
static struct node nodes[NODE_MAX];
static int node_count, node_peak;
static struct sym syms[SYM_MAX];
static int sym_count, first_own;
static struct sym *hash[128];
static struct sym *scope[LOCAL_MAX];
static int scope_count;
static struct sym *all_locals;
static struct sym *defining;
static int loop_depth, has_try;
static struct type *result_type;
static struct sym *print_sym, *putc_sym, *memcpy_sym, *pow_sym;
int top_kind;

static void done(void)		/* read, but the token after it not yet: at a prompt it is not typed */
{
	tok = ' ';
	tok_s[0] = 0;
}
static void expect_end(void)
{
	if (tok != ';')
		error("; expected before ", tok == T_EOF ? "the end" : tok_s);
	done();
}
static struct type *started;	/* type and stars read ahead by parse_top() */
static struct node *expression(void);
static struct node *assignment(void);
static struct node *unary(void);
static struct node *statement(void);
static struct type *declarator(struct type *t, char *name);
static void declaration(struct type *base, int is_static, struct node **list);

int nodes_peak(void) { return node_peak; }
int syms_used(void) { return sym_count; }

/* ---- types ---- */
static struct type *new_type(int kind, int size, int align)
{
	struct type *t = pool(sizeof(struct type));

	t->kind = kind;
	t->size = size;
	t->align = align;
	return t;
}
static struct type *pointer_to(struct type *t)
{
	if (!t->ptr) {
		t->ptr = new_type(KPTR, 4, 4);
		t->ptr->base = t;
		t->ptr->uns = 1;
	}
	return t->ptr;
}
static struct type *array_of(struct type *t, int n)
{
	struct type *a = new_type(KARR, t->size * n, t->align);

	a->base = t;
	a->count = n;
	return a;
}
static int hash_of(char *s)
{
	unsigned h = 0;

	while (*s)
		h = h * 31 + *s++;
	return h & 127;
}
struct sym *find_global(char *name)
{
	struct sym *s;

	for (s = hash[hash_of(name)]; s; s = s->next)
		if (same(s->name, name))
			return s;
	return 0;
}
static struct sym *new_sym(char *name, int kind, struct type *type)
{
	struct sym *s;

	if (sym_count == SYM_MAX)
		error("too many names", 0);
	s = &syms[sym_count++];
	s->name = name;
	s->kind = kind;
	s->type = type;
	s->reg = -1;
	return s;
}
struct sym *add_global(char *name, int kind)
{
	struct sym *s = new_sym(name, kind, 0);
	int h = hash_of(name);

	s->next = hash[h];
	hash[h] = s;
	return s;
}
static void add_type(char *name, struct type *t) { add_global(name, SCLASS)->type = t; }

/* ---- nodes ---- */
static struct node *node(int op, struct type *type, struct node *l, struct node *r)
{
	struct node *n;
	char *p;
	int i;

	if (node_count == NODE_MAX)
		error("function too long", 0);
	n = &nodes[node_count++];
	if (node_count > node_peak)
		node_peak = node_count;
	p = (char *)n;
	for (i = 0; i < (int)sizeof(*n); i++)
		p[i] = 0;
	n->op = op;
	n->type = type;
	n->l = l;
	n->r = r;
	return n;
}
static struct node *number(I64 v)
{
	struct node *n = node(N_NUM, t_i64, 0, 0);

	n->v = v;
	return n;
}
static struct node *local_node(struct sym *s)
{
	struct node *n = node(N_LVAR, s->type, 0, 0);

	n->sym = s;
	s->weight += 1 << (loop_depth > 4 ? 12 : 3 * loop_depth);
	return n;
}
static struct node *global_node(struct sym *s)
{
	struct node *n = node(N_GVAR, s->type, 0, 0);

	n->sym = s;
	return n;
}
static struct sym *new_local(char *name, struct type *type)
{
	struct sym *s;

	if (scope_count == LOCAL_MAX)
		error("too many local variables", 0);
	s = new_sym(name, SLOCAL, type);
	s->next = all_locals;
	all_locals = s;
	scope[scope_count++] = s;
	return s;
}
static struct sym *temp(struct type *type) { return new_local("", type); }

static int is_lvalue(struct node *n) { return n->op == N_LVAR || n->op == N_GVAR || n->op == N_DEREF; }
static struct node *address(struct node *n)
{
	struct node *a;

	if (n->op == N_DEREF && !n->off) {
		if (n->l->type->kind == KPTR && n->l->type->base == n->type)
			return n->l;
		a = node(N_CAST, pointer_to(n->type), n->l, 0);
		return a;
	}
	if (!is_lvalue(n))
		error("this has no address", 0);
	if (n->op == N_LVAR)
		n->sym->taken = 1;
	return node(N_ADDR_OF, pointer_to(n->type), n, 0);
}
/* arrays and functions stand for their addresses */
static struct node *decay(struct node *n)
{
	struct node *a;

	if (n->type->kind == KARR) {
		a = address(n);
		if (a->op != N_ADDR_OF)
			a = node(N_CAST, 0, a, 0);
		a->type = pointer_to(n->type->base);
		return a;
	}
	if (n->type->kind == KFUNC && is_lvalue(n))
		return address(n);
	return n;
}
/* the part of lvalue n that lies off bytes further on */
static struct node *part(struct node *n, int off, struct type *type)
{
	struct node *m;

	if (!is_lvalue(n))
		error("not something with parts", 0);
	m = node(n->op, type, n->l, 0);
	m->sym = n->sym;
	m->off = n->off + off;
	if (n->op == N_LVAR)
		n->sym->taken = 1;
	return m;
}
static struct node *deref(struct node *p)
{
	struct node *n;

	p = decay(p);
	if (p->type->kind != KPTR)
		error("not a pointer", 0);
	if (p->op == N_ADDR_OF)
		return part(p->l, 0, p->type->base);
	n = node(N_DEREF, p->type->base, p, 0);
	if (p->op == N_ADD && p->r->op == N_NUM) {	/* p + 8: into the instruction */
		n->off = (int)p->r->v;
		n->l = p->l;
	}
	return n;
}
static int is_num(struct type *t) { return t->kind == KINT || t->kind == KPTR || t->kind == KF64; }
static int is_unsigned(struct type *t) { return (t->kind == KINT && t->uns && t->size == 8) || t->kind == KPTR; }
static struct node *to_float(struct node *n)
{
	struct node *f;

	if (n->type->kind == KF64)
		return n;
	if (n->op == N_NUM) {
		n = number(is_unsigned(n->type) ? hc_utod(n->v) : hc_itod(n->v));
		n->type = t_f64;
		return n;
	}
	f = node(N_I2F, t_f64, n, 0);
	f->flag = is_unsigned(n->type);
	return f;
}
static struct node *to_int(struct node *n)
{
	if (n->type->kind != KF64)
		return n;
	if (n->op == N_NUM)
		return number(hc_dtoi(n->v));
	return node(N_F2I, t_i64, n, 0);
}
static I64 narrow(I64 v, struct type *t)
{
	switch (t->size) {
	case 1: return t->uns ? (I64)(v & 255) : (I64)(signed char)v;
	case 2: return t->uns ? (I64)(v & 65535) : (I64)(short)v;
	case 4: return t->uns ? (I64)(U64)(U32)v : (I64)(int)v;
	}
	return v;
}
/* a value as an argument, or to be stored in a t */
static struct node *convert(struct node *n, struct type *t)
{
	n = decay(n);
	if (n->type->kind == KU0)
		error("U0 has no value", 0);
	if (t->kind == KF64)
		return to_float(n);
	if (n->type->kind == KF64)
		return to_int(n);
	return n;
}
static struct node *cast(struct node *n, struct type *t)
{
	struct node *c;

	if (n->type->kind == KCLASS)
		return part(n, 0, t);
	n = convert(n, t);
	if (t->kind == KU0 || t->kind == KF64)
		return n;
	if (n->op == N_NUM) {
		c = number(narrow(n->v, t));
		c->type = t;
		return c;
	}
	c = node(N_CAST, t, n, 0);
	return c;
}
static I64 fold(int op, I64 a, I64 b, int uns)
{
	switch (op) {
	case N_ADD: return a + b;
	case N_SUB: return a - b;
	case N_MUL: return a * b;
	case N_DIV: return uns ? (I64)((U64)a / (U64)b) : a / b;
	case N_MOD: return uns ? (I64)((U64)a % (U64)b) : a % b;
	case N_AND: return a & b;
	case N_OR: return a | b;
	case N_XOR: return a ^ b;
	case N_SHL: return (I64)((U64)a << ((int)b & 63));
	case N_SHR: return uns ? (I64)((U64)a >> ((int)b & 63)) : a >> ((int)b & 63);
	case N_LT: return uns ? (U64)a < (U64)b : a < b;
	case N_LE: return uns ? (U64)a <= (U64)b : a <= b;
	case N_GT: return uns ? (U64)a > (U64)b : a > b;
	case N_GE: return uns ? (U64)a >= (U64)b : a >= b;
	case N_EQ: return a == b;
	case N_NE: return a != b;
	}
	return 0;
}
static I64 fold_float(int op, U64 a, U64 b)
{
	switch (op) {
	case N_ADD: return hc_dadd(a, b);
	case N_SUB: return hc_dsub(a, b);
	case N_MUL: return hc_dmul(a, b);
	case N_DIV: return hc_ddiv(a, b);
	case N_LT: return hc_dlt(a, b);
	case N_LE: return hc_dle(a, b);
	case N_GT: return hc_dlt(b, a);
	case N_GE: return hc_dle(b, a);
	case N_EQ: return hc_deq(a, b);
	case N_NE: return !hc_deq(a, b);
	}
	return 0;
}
static struct node *binary(int op, struct node *l, struct node *r)
{
	struct type *t = t_i64;
	struct node *n;
	int compare = op >= N_LT && op <= N_NE, uns, size;

	l = decay(l);
	r = decay(r);
	if (!is_num(l->type) || !is_num(r->type))
		error("operand is not a number", 0);
	if (l->type->kind == KF64 || r->type->kind == KF64) {
		if (op > N_DIV && !compare && op != N_MOD)
			error("operator not for F64", 0);
		l = to_float(l);
		r = to_float(r);
		if (l->op == N_NUM && r->op == N_NUM && op != N_MOD) {
			n = number(fold_float(op, l->v, r->v));
			if (!compare)
				n->type = t_f64;
			return n;
		}
		n = node(op, compare ? t_i64 : t_f64, l, r);
		n->flag = 2;
		return n;
	}
	if (!compare && l->type->kind == KPTR && (op == N_ADD || op == N_SUB)) {
		size = l->type->base->size;
		if (r->type->kind == KPTR) {
			if (op == N_ADD)
				error("pointer + pointer", 0);
			n = node(N_SUB, t_i64, l, r);
			n->flag = 4;	/* both 32-bit, difference signed */
			return size > 1 ? binary(N_DIV, n, number(size)) : n;
		}
		if (size > 1)
			r = binary(N_MUL, r, number(size));
		t = l->type;
		if (l->op == N_ADD && l->r->op == N_NUM && r->op == N_NUM) {
			r = number(op == N_ADD ? l->r->v + r->v : l->r->v - r->v);
			l = l->l;
			op = N_ADD;
		} else if (op == N_SUB && r->op == N_NUM) {
			r = number(-r->v);
			op = N_ADD;
		}
		return node(op, t, l, r);
	}
	if (op == N_ADD && r->type->kind == KPTR)
		return binary(op, r, l);
	uns = is_unsigned(l->type) || is_unsigned(r->type);
	if (op == N_SHR || op == N_SHL)
		uns = is_unsigned(l->type);
	if (l->op == N_NUM && r->op == N_NUM && !((op == N_DIV || op == N_MOD) && !r->v)) {
		n = number(fold(op, l->v, r->v, uns));
		if (uns && !compare)
			n->type = t_u64;
		return n;
	}
	if (l->op == N_NUM && (op == N_ADD || op == N_MUL || op == N_AND || op == N_OR || op == N_XOR)) {
		n = l;
		l = r;
		r = n;
	}
	if (op == N_SUB && r->op == N_NUM) {
		op = N_ADD;
		r = number(-r->v);
	}
	if (op == N_MUL && r->op == N_NUM && r->v > 0 && !(r->v & (r->v - 1))) {
		for (size = 0; (r->v >> size) != 1; size++)
			;
		if (!size)
			return l;
		op = N_SHL;
		r = number(size);
	}
	n = node(op, uns && !compare ? t_u64 : t_i64, l, r);
	n->flag = uns;
	return n;
}
static struct node *comma(struct node *a, struct node *b)
{
	struct node *n = node(N_COMMA, b->type, a, b);

	return n;
}
static struct node *assign(struct node *l, struct node *r)
{
	struct node *n;

	if (!is_lvalue(l))
		error("cannot be assigned to", 0);
	if (l->type->kind == KCLASS) {
		if (r->type->kind != KCLASS || r->type->size != l->type->size)
			error("not the same class", 0);
		n = node(N_CALL, t_u0, 0, 0);
		n->sym = memcpy_sym;
		builtin_code(memcpy_sym);
		n->n = 3;
		n->x = address(l);
		n->x = node(N_COMMA, n->x->type, 0, n->x);	/* arguments: a list of these */
		n->x->next = node(N_COMMA, t_str, 0, address(r));
		n->x->next->next = node(N_COMMA, t_i64, 0, number(l->type->size));
		return n;
	}
	if (l->type->kind == KARR || l->type->kind == KFUNC)
		error("cannot be assigned to", 0);
	r = convert(r, l->type);
	return node(N_ASSIGN, l->type, l, r);
}
static int stable(struct node *n)	/* may be evaluated twice */
{
	if (n->op == N_LVAR || n->op == N_GVAR)
		return 1;
	return n->op == N_DEREF && (n->l->op == N_LVAR || n->l->op == N_GVAR) && n->l->type->kind == KPTR;
}
/* l op= r; the target's address is found once */
static struct node *operate(int op, struct node *l, struct node *r)
{
	struct node *a, *before = 0, *n;
	struct sym *t;

	if (!is_lvalue(l))
		error("cannot be assigned to", 0);
	if (!stable(l)) {
		a = address(l);
		t = temp(a->type);
		before = node(N_ASSIGN, a->type, local_node(t), a);
		n = l;
		l = node(N_DEREF, n->type, local_node(t), 0);
	}
	n = assign(l, binary(op, l, r));
	return before ? comma(before, n) : n;
}
static struct node *step(struct node *l, int by, int after)
{
	struct node *a, *before = 0, *n;
	struct sym *t;

	if (!after)
		return operate(N_ADD, l, number(by));
	if (!is_lvalue(l))
		error("cannot be assigned to", 0);
	if (!stable(l)) {
		a = address(l);
		t = temp(a->type);
		before = node(N_ASSIGN, a->type, local_node(t), a);
		l = node(N_DEREF, l->type, local_node(t), 0);
	}
	t = temp(l->type);
	n = comma(node(N_ASSIGN, l->type, local_node(t), l), assign(l, binary(N_ADD, local_node(t), number(by))));
	n = comma(n, local_node(t));
	n->flag = 1;	/* as a statement the old value is not needed: see effect() */
	n->x = before;
	n->r->next = l;
	n->n = by;
	return before ? comma(before, n) : n;
}

/* ---- names ---- */
static struct sym *find_local(char *name)
{
	int i;

	for (i = scope_count - 1; i >= 0; i--)
		if (same(scope[i]->name, name))
			return scope[i];
	return 0;
}
static struct type *last_type;
static struct type *type_named(void)
{
	struct sym *s;

	if (tok != T_ID || find_local(tok_s))
		return 0;
	s = find_global(tok_s);
	return last_type = s && s->kind == SCLASS ? s->type : 0;
}
static struct type *stars(struct type *t)
{
	while (accept("*"))
		t = pointer_to(t);
	return t;
}
static struct sym *member_of(struct type *t, char *name)
{
	struct sym *m;

	for (; t; t = t->parent)
		for (m = t->members; m; m = m->next)
			if (same(m->name, name))
				return m;
	return 0;
}
static int new_string(char *s, int n)
{
	int at = data_pos, i;

	data_room(n + 1);
	for (i = 0; i < n; i++)
		data[data_pos++] = s[i];
	data[data_pos++] = 0;
	return at;
}
static struct node *string_node(void)
{
	struct node *n = node(N_STR, t_str, 0, 0);

	n->v = new_string(tok_s, tok_len);
	n->n = tok_len + 1;
	next();
	return n;
}
static I64 constant(void)
{
	struct node *n = to_int(assignment());

	if (n->op != N_NUM)
		error("constant expected", 0);
	return n->v;
}

/* ---- expressions ---- */
static struct node *argument(struct node *value)
{
	return node(N_COMMA, value->type, 0, value);
}
/* the call of s, or of the pointer f; the '(' is behind us unless bare */
static struct node *call(struct sym *s, struct node *f, int bare)
{
	struct type *t = s ? s->type : f->type;
	struct node *n = node(N_CALL, 0, f, 0);
	struct node *last = 0, *a;
	struct sym *p;
	int extra = 0, k = 0;

	if (t->kind == KPTR)
		t = t->base;
	if (t->kind != KFUNC)
		error("not a function", 0);
	n->sym = s;
	n->type = t->base;
	if (s && s->kind == SBUILTIN)
		builtin_code(s);
	for (p = t->members; p; p = p->next, k++) {
		if (bare || is(",") || is(")")) {
			if (!p->has_default)
				error("argument missing in call of ", s ? s->name : 0);
			a = number(p->init);
			if (p->init_at) {
				a->op = N_STR;
				a->type = t_str;
			} else if (p->type->kind == KF64)
				a->type = t_f64;
		} else
			a = convert(assignment(), p->type);
		a = argument(a);
		if (last)
			last->next = a;
		else
			n->x = a;
		last = a;
		if (!bare && !is(")") && (p->next || t->variadic))
			expect(",");
	}
	if (t->variadic) {
		struct node *count = argument(number(0));
		if (last)
			last->next = count;
		else
			n->x = count;
		last = count;
		k++;
		while (!bare && !is(")")) {
			a = decay(assignment());
			if (a->type->kind == KU0 || a->type->kind == KCLASS)
				error("this cannot be an argument", 0);
			a = argument(a);
			last = last->next = a;
			extra++;
			if (!is(")"))
				expect(",");
		}
		count->r->v = extra;
	}
	n->n = k + extra;
	if (!bare) {
		if (!is(")"))
			error("too many arguments in call of ", s ? s->name : 0);
		next();
	}
	return n;
}
static int is_argv(struct node *n)
{
	while (n && (n->op == N_DEREF || n->op == N_ADD || n->op == N_ADDR_OF || n->op == N_CAST))
		n = n->l;
	return n && n->op == N_LVAR && n->sym->quiet;
}
static struct node *postfix(struct node *n)
{
	struct type *t;
	struct sym *m;
	struct node *i;

	for (;;) {
		if (tok == '(') {
			next();
			t = type_named();
			if (t) {
				next();
				t = stars(t);
				expect(")");
				if (is_argv(n) && n->op == N_DEREF)
					n = t->kind == KF64 ? part(n, 0, t_f64) : cast(n, t);	/* the bits as they are */
				else
					n = cast(n, t);
			} else
				n = call(0, decay(n), 0);
		} else if (accept("[")) {
			i = to_int(expression());
			expect("]");
			n = decay(n);
			if (n->type->kind != KPTR)
				error("not an array", 0);
			n = deref(binary(N_ADD, n, i));
		} else if (is(".") || is("->")) {
			if (is("->"))
				n = deref(n);
			next();
			if (n->type->kind != KCLASS) {	/* i.u8[2]: parts of a number, the lowest first */
				t = type_named();
				if (!t || t->kind != KINT || t->size > n->type->size || n->type->kind == KU0) {
					char low[64];
					int k;
					for (k = 0; tok_s[k]; k++)
						low[k] = k ? tok_s[k] : tok_s[k] & ~32;
					low[k] = 0;
					m = find_global(low);
					t = m && m->kind == SCLASS ? m->type : 0;
					if (!t || t->kind != KINT || t->size > n->type->size || n->type->kind == KU0)
						error("not a class", 0);
				}
				next();
				expect("[");
				i = to_int(expression());
				expect("]");
				if (i->op == N_NUM)
					n = part(n, n->type->size - t->size * ((int)i->v + 1), t);
				else {
					struct node *a = address(n);
					a = node(N_CAST, pointer_to(t), a, 0);
					n = deref(binary(N_ADD, a, binary(N_SUB, number(n->type->size / t->size - 1), i)));
				}
				continue;
			}
			if (tok != T_ID)
				error("member expected", 0);
			m = member_of(n->type, tok_s);
			if (!m)
				error("no such member: ", tok_s);
			next();
			n = part(n, m->off, m->type);
		} else if (is("++") || is("--")) {
			int by = tok == '+' ? 1 : -1;
			next();
			n = step(n, by, 1);
		} else
			return n;
	}
}
static struct node *primary(void)
{
	struct node *n;
	struct sym *s;
	struct type *t;
	char name[64];
	int i;

	switch (tok) {
	case T_NUM:
	case T_CHAR:
		n = number(tok_v);
		if (tok == T_NUM && tok_v < 0)
			n->type = t_u64;
		next();
		return n;
	case T_F64:
		n = number(tok_v);
		n->type = t_f64;
		next();
		return n;
	case T_STR:
		return string_node();
	case '(':
		next();
		n = expression();
		expect(")");
		return n;
	case T_ID:
		break;
	default:
		if (tok == T_EOF)
			error("end of text in an expression", 0);
		error("expression expected before ", tok_s);
	}
	if (accept("sizeof")) {
		expect("(");
		t = type_named();
		if (t) {
			next();
			t = stars(t);
			while (accept(".")) {
				s = member_of(t, tok_s);
				if (!s)
					error("no such member: ", tok_s);
				t = s->type;
				next();
			}
			i = t->size;
		} else {
			i = tok == T_CHAR ? tok_len : -1;
			n = expression();
			if (i < 0)
				i = n->op == N_STR ? n->n : n->type->size;
		}
		expect(")");
		return number(i);
	}
	if (accept("offset")) {
		expect("(");
		t = type_named();
		if (!t)
			error("class expected", 0);
		next();
		i = 0;
		while (accept(".")) {
			s = member_of(t, tok_s);
			if (!s)
				error("no such member: ", tok_s);
			i += s->off;
			t = s->type;
			next();
		}
		expect(")");
		return number(i);
	}
	s = find_local(tok_s);
	if (s) {
		next();
		return s->at == AT_DATA ? global_node(s) : local_node(s);
	}
	s = find_global(tok_s);
	if (!s) {
		if (same(tok_s, "TRUE") || same(tok_s, "FALSE") || same(tok_s, "NULL") || same(tok_s, "ON") || same(tok_s, "OFF")) {
			i = tok_s[0] == 'T' || same(tok_s, "ON");
			next();
			return number(i);
		}
		error("undefined: ", tok_s);
	}
	for (i = 0; (name[i] = tok_s[i]); i++)
		;
	next();
	if (s->kind == SGLOBAL)
		return global_node(s);
	if (s->kind == SFUNC || s->kind == SBUILTIN)
		return accept("(") ? call(s, 0, 0) : call(s, 0, 1);
	error("not a value: ", name);
	return 0;
}
static struct node *unary(void)
{
	struct node *n;
	struct sym *s;

	if (accept("-")) {
		n = decay(unary());
		if (n->type->kind == KF64) {
			if (n->op == N_NUM) {
				n->v ^= (U64)1 << 63;
				return n;
			}
			n = node(N_NEG, t_f64, n, 0);
			n->flag = 2;
			return n;
		}
		if (n->op == N_NUM)
			return number(-n->v);
		return node(N_NEG, t_i64, n, 0);
	}
	if (accept("+"))
		return unary();
	if (accept("!")) {
		n = decay(unary());
		if (n->op == N_NUM)
			return number(n->type->kind == KF64 ? !(n->v << 1) : !n->v);
		return node(N_NOT, t_i64, n, 0);
	}
	if (accept("~")) {
		n = to_int(decay(unary()));
		if (n->op == N_NUM) {
			struct type *t = is_unsigned(n->type) ? t_u64 : t_i64;
			n = number(~n->v);
			n->type = t;
			return n;
		}
		return node(N_BNOT, n->type->kind == KINT && n->type->uns && n->type->size == 8 ? t_u64 : t_i64, n, 0);
	}
	if (accept("*"))
		return deref(unary());
	if (is("++") || is("--")) {
		int by = tok == '+' ? 1 : -1;
		next();
		return step(unary(), by, 0);
	}
	if (accept("&")) {
		if (tok == T_ID && !find_local(tok_s)) {
			s = find_global(tok_s);
			if (s && (s->kind == SFUNC || s->kind == SBUILTIN)) {
				next();
				if (s->kind == SBUILTIN)
					builtin_code(s);
				n = node(N_FUNC, pointer_to(s->type), 0, 0);
				n->sym = s;
				return n;
			}
		}
		n = unary();
		return address(n);
	}
	return postfix(primary());
}
/* TempleOS' order: shifts and powers bind closest, & ^ | before + and - */
static struct { char s[3]; char level, op; } operators[] = {
	{ "`", 11, N_HELP }, { "<<", 11, N_SHL }, { ">>", 11, N_SHR },
	{ "*", 10, N_MUL }, { "/", 10, N_DIV }, { "%", 10, N_MOD },
	{ "&", 9, N_AND }, { "^", 8, N_XOR }, { "|", 7, N_OR },
	{ "+", 6, N_ADD }, { "-", 6, N_SUB },
	{ "<", 5, N_LT }, { "<=", 5, N_LE }, { ">", 5, N_GT }, { ">=", 5, N_GE },
	{ "==", 4, N_EQ }, { "!=", 4, N_NE },
	{ "&&", 3, N_LAND }, { "^^", 2, N_LXOR }, { "||", 1, N_LOR }, { "", 0, 0 }
};
static struct node *truth(struct node *n)
{
	n = decay(n);
	if (n->type->kind == KU0 || n->type->kind == KCLASS)
		error("not a condition", 0);
	return n;
}
static struct node *binary_level(int level)
{
	struct node *l, *r, *all = 0, *t;
	int i;
	struct sym *v;

	if (level > 11)
		return unary();
	l = binary_level(level + 1);
	while (tok > ' ') {
		for (i = 0; operators[i].level; i++)
			if (operators[i].level == level && same(operators[i].s, tok_s))
				break;
		if (!operators[i].level)
			break;
		next();
		r = binary_level(level + 1);
		if (level == 5 || level == 4) {
			/* a < b < c: every pair, each value once */
			int more = 0, k;
			for (k = 0; operators[k].level; k++)
				if (operators[k].level == level && same(operators[k].s, tok_s))
					more = 1;
			if (more && r->op != N_NUM) {
				r = decay(r);
				v = temp(r->type->kind == KINT ? (r->type->uns && r->type->size == 8 ? t_u64 : t_i64) : r->type);
				t = binary(operators[i].op, l, comma(node(N_ASSIGN, v->type, local_node(v), r), local_node(v)));
				l = local_node(v);
			} else {
				t = binary(operators[i].op, l, r);
				l = r;
			}
			if (all)
				t = node(N_LAND, t_i64, all, t);
			all = t;
			if (!more)
				l = all, all = 0;
			continue;
		}
		if (level <= 3) {
			l = node(operators[i].op, t_i64, truth(l), truth(r));
			if (l->l->op == N_NUM && l->r->op == N_NUM) {
				int a = l->l->v != 0, b = l->r->v != 0;
				l = number(level == 3 ? a && b : level == 2 ? a != b : a || b);
			}
			continue;
		}
		if (operators[i].op == N_HELP) {	/* power: always F64 */
			t = node(N_CALL, t_f64, 0, 0);
			t->sym = pow_sym;
			builtin_code(pow_sym);
			t->x = node(N_COMMA, t_f64, 0, to_float(decay(l)));
			t->x->next = node(N_COMMA, t_f64, 0, to_float(decay(r)));
			t->n = 2;
			l = t;
			continue;
		}
		if (level > 6 && operators[i].op != N_DIV && operators[i].op != N_MUL && operators[i].op != N_MOD) {
			l = to_int(decay(l));
			r = to_int(decay(r));
		}
		l = binary(operators[i].op, l, r);
	}
	return l;
}
static struct node *assignment(void)
{
	struct node *l = binary_level(1), *r;
	static char *names = "+=-=*=/=%=&=|=^=";
	static char ops[] = { N_ADD, N_SUB, N_MUL, N_DIV, N_MOD, N_AND, N_OR, N_XOR };
	int i;

	if (accept("="))
		return assign(l, assignment());
	if (is("<<=") || is(">>=")) {
		i = tok == '<' ? N_SHL : N_SHR;
		next();
		return operate(i, l, to_int(assignment()));
	}
	for (i = 0; names[i]; i += 2)
		if (tok == names[i] && tok_s[1] == '=' && !tok_s[2]) {
			next();
			r = decay(assignment());
			return operate(ops[i / 2], l, r);
		}
	return l;
}
static struct node *expression(void)
{
	struct node *n = assignment();

	while (accept(","))
		n = comma(n, assignment());
	return n;
}
/* evaluated for what it does: x++ needs no old value then */
static struct node *effect(struct node *n)
{
	if (n->op == N_COMMA && n->flag == 1)
		return operate(N_ADD, n->r->next, number(n->n));
	if (n->op == N_COMMA)
		n->r = effect(n->r);
	return n;
}

/* ---- declarations ---- */
static void skip_modifiers(int *is_static, int *is_extern)
{
	for (;;) {
		if (accept("static"))
			*is_static = 1;
		else if (is("extern") || is("_extern") || is("import") || is("_import")) {
			next();
			*is_extern = 1;
			if (tok == T_STR)
				next();
		} else if (!accept("public") && !accept("lock") && !accept("reg") && !accept("noreg") && !accept("interrupt") &&
			   !accept("haserrcode") && !accept("argpop") && !accept("noargpop"))
			return;
	}
}
/* "(" is behind us: the parameters of a function giving result */
static struct type *parameters(struct type *result)
{
	struct type *t = new_type(KFUNC, 0, 1), *pt;
	struct sym *p, *last = 0;
	struct node *n;
	char name[64];
	int st = 0, ex = 0;

	t->base = result;
	while (!accept(")")) {
		if (accept("...")) {
			t->variadic = 1;
			expect(")");
			break;
		}
		skip_modifiers(&st, &ex);
		pt = type_named();
		if (!pt)
			error("type expected before ", tok_s);
		next();
		name[0] = 0;
		pt = declarator(pt, name);
		if (pt->kind == KU0 && !name[0] && is(")"))
			continue;
		if (pt->kind == KARR)
			pt = pointer_to(pt->base);
		if (pt->kind == KCLASS || pt->kind == KU0)
			error("parameter must be a number or a pointer", 0);
		p = new_sym(keep(name), SMEMBER, pt);
		if (accept("=")) {
			n = assignment();
			p->has_default = 1;
			if (n->op == N_STR)
				p->init_at = 1;
			else {
				n = convert(n, pt);
				if (n->op != N_NUM)
					error("default is not a constant", 0);
			}
			p->init = n->v;
		}
		if (last)
			last->next = p;
		else
			t->members = p;
		last = p;
		t->count++;
		if (!is(")"))
			expect(",");
	}
	return t;
}
static struct type *arrays(struct type *t)
{
	int n;

	if (!accept("["))
		return t;
	n = is("]") ? 0 : (int)constant();
	expect("]");
	t = arrays(t);
	return array_of(t, n);
}
/* stars, name, (*name)(...), [n] */
static struct type *declarator(struct type *t, char *name)
{
	int i, levels, count = -1;

	t = started ? started : stars(t);
	started = 0;
	if (tok == '(') {	/* only the pointer to a function has this form */
		next();
		for (levels = 0; accept("*"); levels++)
			;
		if (!levels)
			error("(*name) expected", 0);
		if (tok == T_ID) {
			for (i = 0; (name[i] = tok_s[i]); i++)
				;
			next();
		}
		if (accept("[")) {
			count = is("]") ? 0 : (int)constant();
			expect("]");
		}
		expect(")");
		expect("(");
		t = parameters(t);
		while (levels--)
			t = pointer_to(t);
		return count >= 0 ? array_of(t, count) : t;
	}
	if (tok == T_ID) {
		for (i = 0; (name[i] = tok_s[i]); i++)
			;
		next();
	}
	return arrays(t);
}
static void class_body(struct type *t, int is_union, struct sym **last)
{
	struct type *base, *m;
	struct sym *s;
	char name[64];
	int place, inner, a, b = 0;

	expect("{");
	while (!accept("}")) {
		if (accept(";"))
			continue;
		if (tok == T_EOF)
			error("} missing", 0);
		if (is("union") || is("class")) {	/* without a name: its members are ours */
			inner = is("union");
			next();
			if (tok == '{') {
				struct type *u = new_type(KCLASS, 0, 1);
				struct sym *first = 0, *e = 0;
				class_body(u, inner, &e);
				first = u->members;
				a = is_union ? 0 : (t->size + u->align - 1) & -u->align;
				for (s = first; s; s = s->next)
					s->off += a;
				if (first) {
					if (*last)
						(*last)->next = first;
					else
						t->members = first;
					*last = e;
				}
				if (a + u->size > t->size)
					t->size = a + u->size;
				if (u->align > t->align)
					t->align = u->align;
				accept(";");
				continue;
			}
		}
		skip_modifiers(&a, &b);
		base = type_named();
		if (!base)
			error("type expected before ", tok_s);
		next();
		do {
			name[0] = 0;
			m = declarator(base, name);
			if (!name[0])
				error("name expected", 0);
			if ((m->kind == KCLASS && !m->size && m == t))
				error("a member without a size", 0);
			place = is_union ? 0 : (t->size + m->align - 1) & -m->align;
			s = new_sym(keep(name), SMEMBER, m);
			s->off = place;
			if (*last)
				(*last)->next = s;
			else
				t->members = s;
			*last = s;
			if (place + m->size > t->size)
				t->size = place + m->size;
			if (m->align > t->align)
				t->align = m->align;
			while (tok == T_ID) {	/* meta data: format "..." */
				next();
				assignment();
			}
		} while (accept(","));
		expect(";");
	}
	if (t->align > 4)
		t->align = 4;
	t->size = (t->size + t->align - 1) & -t->align;
}
static struct type *class_definition(void)
{
	int is_union = is("union");
	struct sym *s, *last = 0, *p;
	struct type *t;

	next();
	if (tok != T_ID)
		error("class name expected", 0);
	s = find_global(tok_s);
	if (!s || s->kind != SCLASS || s->type->size) {
		s = add_global(keep(tok_s), SCLASS);
		s->type = new_type(KCLASS, 0, 1);
	}
	t = s->type;
	next();
	if (accept(":")) {
		p = tok == T_ID ? find_global(tok_s) : 0;
		if (!p || p->kind != SCLASS || p->type->kind != KCLASS)
			error("not a class: ", tok_s);
		next();
		t->parent = p->type;
		t->size = p->type->size;
		t->align = p->type->align;
	}
	if (tok == '{')
		class_body(t, is_union, &last);
	return t;
}
static void align_data(int a)
{
	while (data_pos & (a - 1)) {
		data_room(1);
		data[data_pos++] = 0;
	}
}
static void place_global(struct sym *s, int is_extern)
{
	int i;

	if (is_extern)
		return;
	align_data(4);
	data_room(s->type->size);
	s->at = AT_DATA;
	s->off = data_pos;
	s->defined = 1;
	for (i = 0; i < s->type->size; i++)
		data[data_pos++] = 0;
}
/* { ... } or a value for the lvalue n, as assignments; the elements an open array got */
static int initializer(struct node *n, struct node **list, struct node **last)
{
	struct type *t = n->type;
	struct node *s;
	struct sym *m;
	int i = 0;

	if (t->kind == KARR && t->base->size == 1 && tok == T_STR) {
		for (i = 0; i < tok_len + 1 && (!t->count || i < t->count); i++) {
			s = node(S_EXPR, 0, assign(part(n, i, t->base), number(i < tok_len ? tok_s[i] & 255 : 0)), 0);
			if (*last)
				(*last)->next = s;
			else
				*list = s;
			*last = s;
		}
		next();
		return i;
	}
	if ((t->kind == KARR || t->kind == KCLASS) && accept("{")) {
		m = t->members;
		while (!accept("}")) {
			if (t->kind == KARR) {
				if (t->count && i >= t->count)
					error("too many values", 0);
				initializer(part(n, i * t->base->size, t->base), list, last);
				i++;
			} else {
				if (accept(".")) {
					m = member_of(t, tok_s);
					next();
					expect("=");
				}
				if (!m)
					error("too many values", 0);
				initializer(part(n, m->off, m->type), list, last);
				m = m->next;
			}
			if (!is("}"))
				expect(",");
		}
		return i;
	}
	s = node(S_EXPR, 0, assign(n, assignment()), 0);
	if (*last)
		(*last)->next = s;
	else
		*list = s;
	*last = s;
	return 1;
}
static void run_nodes(struct node *list)
{
	struct function f;
	int start;

	f.type = 0;
	f.params = 0;
	f.locals = all_locals;
	f.body = node(S_BLOCK, 0, list, 0);
	f.has_try = has_try;
	start = gen_function(&f);
	run_code(start, 1);
}
static void function_definition(struct type *t, char *name, int is_extern)
{
	struct sym *s = find_global(name), *p, *l;
	struct function f;
	int i;

	if (!s || s->kind != SFUNC || (s->defined && tok == '{')) {
		if (s && s->kind == SBUILTIN && tok != '{')
			return;		/* known better already */
		s = add_global(keep(name), SFUNC);
		defining = s;
	}
	s->type = t;
	if (tok != '{')
		return;
	scope_count = 0;
	all_locals = 0;
	loop_depth = 0;
	for (p = t->members, i = 0; p; p = p->next, i++) {
		l = new_local(p->name, p->type);
		l->is_param = 1;
		l->off = 8 * i;
	}
	if (t->variadic) {
		l = new_local("argc", t_i64);
		l->is_param = 1;
		l->off = 8 * i++;
		l = new_local("argv", array_of(t_i64, 1));
		l->is_param = 1;
		l->quiet = 1;	/* marks it for casts */
		l->off = 8 * i;
	}
	result_type = t->base;
	waiting++;
	f.body = statement();
	waiting--;
	f.type = t;
	f.params = t->members;
	f.locals = all_locals;
	f.has_try = has_try;
	i = gen_function(&f);
	s->at = AT_TEXT;
	s->off = i;
	s->defined = 1;
	defining = 0;
	resolve(s);
}
static void declaration(struct type *base, int is_static, struct node **list)
{
	struct type *t;
	struct sym *s;
	struct node *n, *values, *end;
	char name[64];
	int global = !list, count;

	do {
		name[0] = 0;
		values = end = 0;
		if (base) {
			t = declarator(base, name);
			if (!name[0])
				error("name expected before ", tok_s);
			if (t->kind == KU0)
				error("U0 has no value: ", name);
		} else {	/* auto */
			for (count = 0; tok == T_ID && (name[count] = tok_s[count]); count++)
				;
			next();
			if (!is("="))
				error("auto needs a value", 0);
			next();
			n = decay(assignment());
			t = n->type;
			if (t->kind == KINT)
				t = t->uns && t->size == 8 ? t_u64 : t_i64;
		}
		if (global || is_static) {
			if (global)
				s = add_global(keep(name), SGLOBAL);
			else {
				s = new_sym(keep(name), SLOCAL, 0);
				if (scope_count == LOCAL_MAX)
					error("too many local variables", 0);
				scope[scope_count++] = s;
			}
			s->type = t;
			if (t->kind != KARR || t->count)
				place_global(s, is_static == 2);
			n = base ? global_node(s) : node(N_ASSIGN, t, global_node(s), n);
		} else {
			s = new_local(keep(name), t);
			if (t->kind == KARR || t->kind == KCLASS)
				s->taken = 1;
			n = base ? local_node(s) : node(N_ASSIGN, t, local_node(s), n);
		}
		if (!base)
			values = node(S_EXPR, 0, n, 0);
		else if (accept("=")) {
			count = initializer(n, &values, &end);
			if (t->kind == KARR && !t->count) {
				t->count = count;
				t->size = count * t->base->size;
				if (global || is_static)
					place_global(s, 0);
			}
		} else if (t->kind == KARR && !t->count && is_static != 2)
			error("array without a size: ", name);
		if (values) {
			if (global || is_static) {
				/* at once: constants need no function of their own */
				struct sym *mine = all_locals;
				if (!global)
					all_locals = 0;
				run_nodes(values);
				if (!global)
					all_locals = mine;
			} else {
				n = node(S_BLOCK, 0, values, 0);
				n->next = 0;
				if (*list) {
					struct node *e = *list;
					while (e->next)
						e = e->next;
					e->next = n;
				} else
					*list = n;
			}
		}
	} while (accept(","));
	expect_end();
}

/* ---- statements ---- */
static struct node *print_statement(void)
{
	struct node *n, *a, *last, *count;
	int extra = 0;

	if (tok == T_CHAR) {
		n = node(N_CALL, t_u0, 0, 0);
		n->sym = putc_sym;
		builtin_code(putc_sym);
		n->x = argument(assignment());
		n->n = 1;
		return n;
	}
	n = node(N_CALL, t_u0, 0, 0);
	n->sym = print_sym;
	builtin_code(print_sym);
	if (!tok_len) {		/* "" format,...; */
		next();
		if (tok == ';' || tok == ',')
			a = node(N_STR, t_str, 0, 0), a->v = new_string("", 0);
		else
			a = decay(assignment());
	} else
		a = decay(assignment());
	n->x = last = argument(a);
	count = argument(number(0));
	last = last->next = count;
	while (accept(",")) {
		a = decay(assignment());
		if (a->type->kind == KU0 || a->type->kind == KCLASS)
			error("this cannot be printed", 0);
		last = last->next = argument(a);
		extra++;
	}
	count->r->v = extra;
	n->n = 2 + extra;
	return n;
}
static struct node *block(void)
{
	struct node *n = node(S_BLOCK, 0, 0, 0), *last = 0, *s;
	int mark = scope_count;

	waiting++;
	while (!is("}")) {
		if (tok == ' ')
			next();
		if (is("}"))
			break;
		if (tok == T_EOF)
			error("} missing", 0);
		s = statement();
		if (!s)
			continue;
		if (last)
			last->next = s;
		else
			n->l = s;
		last = s;
	}
	waiting--;
	done();
	scope_count = mark;
	return n;
}
/* after a statement: look at the next token only where one can follow */
static void more(void)
{
	if (tok == ' ')
		next();
}
static struct node *switch_statement(void)
{
	struct node *n = node(S_SWITCH, 0, 0, 0), *last = 0, *s;
	struct sym *v;
	int mark = scope_count, group = 0, groups = 0, parents[16], close;
	I64 value = -1;

	close = is("[");
	next();
	s = to_int(decay(expression()));
	expect(close ? "]" : ")");
	v = temp(t_i64);
	n->flag = close;
	n->sym = v;
	n->l = node(N_ASSIGN, t_i64, local_node(v), s);
	n->x = local_node(v);
	waiting++;
	expect("{");
	for (;;) {
		more();
		if (is("}"))
			break;
		if (tok == T_EOF)
			error("} missing", 0);
		if (accept("case")) {
			s = node(S_CASE, 0, 0, 0);
			if (is(":"))
				s->v = value + 1;
			else
				s->v = constant();
			value = s->v;
			if (accept("...")) {
				value = constant();
				s->l = number(value);
			} else
				s->l = number(value);
			expect(":");
			s->nested = group;
			s->next = 0;
		} else if (accept("default")) {
			expect(":");
			s = node(S_CASE, 0, 0, 0);
			s->flag = 1;
		} else if (is("start") && peek_char() == ':') {
			next();
			next();
			if (groups == 15)
				error("too many start:", 0);
			parents[++groups] = group;
			group = groups;
			s = node(S_SUB, 0, 0, 0);
			s->flag = 1;
			s->n = parents[group];
			s->nested = group;
		} else if (is("end") && peek_char() == ':' && group) {
			next();
			next();
			s = node(S_SUB, 0, 0, 0);
			s->nested = group;
			group = parents[group];
		} else {
			s = statement();
			if (!s)
				continue;
		}
		if (last)
			last->next = s;
		else
			n->r = s;
		last = s;
	}
	waiting--;
	n->n = groups;
	done();
	scope_count = mark;
	return n;
}
static struct node *statement(void)
{
	struct node *n, *list;
	struct type *t;
	int mark, st = 0, ex = 0;

	more();
	if (tok == ';') {
		done();
		return node(S_BLOCK, 0, 0, 0);
	}
	if (tok == '{') {
		next();
		return block();
	}
	if (tok == T_STR || tok == T_CHAR) {
		n = node(S_EXPR, 0, print_statement(), 0);
		expect_end();
		return n;
	}
	if (tok != T_ID) {
		n = expression();
		n = node(S_EXPR, 0, repl && !waiting ? n : effect(n), 0);
		expect_end();
		return n;
	}
	if (accept("if")) {
		n = node(S_IF, 0, 0, 0);
		waiting++;
		expect("(");
		n->x = truth(expression());
		expect(")");
		n->l = statement();
		waiting--;
		if (!waiting && repl && line_ended())
			return n;	/* typed on its own: no else will come */
		more();
		if (accept("else")) {
			waiting++;
			n->r = statement();
			waiting--;
		}
		return n;
	}
	if (accept("while")) {
		n = node(S_FOR, 0, 0, 0);
		waiting++;
		expect("(");
		loop_depth++;
		n->x = truth(expression());
		expect(")");
		n->r = statement();
		loop_depth--;
		waiting--;
		return n;
	}
	if (accept("do")) {
		n = node(S_DO, 0, 0, 0);
		waiting++;
		loop_depth++;
		n->r = statement();
		more();
		expect("while");
		expect("(");
		n->x = truth(expression());
		loop_depth--;
		waiting--;
		expect(")");
		expect_end();
		return n;
	}
	if (accept("for")) {
		n = node(S_FOR, 0, 0, 0);
		mark = scope_count;
		waiting++;
		expect("(");
		list = 0;
		if ((t = type_named()) || is("auto")) {
			next();
			declaration(t, 0, &list);
			next();
		} else {
			if (tok != ';')
				list = node(S_EXPR, 0, effect(expression()), 0);
			expect(";");
		}
		loop_depth++;
		if (tok != ';')
			n->x = truth(expression());
		expect(";");
		if (tok != ')')
			n->l = node(S_EXPR, 0, effect(expression()), 0);
		expect(")");
		n->r = statement();
		loop_depth--;
		waiting--;
		scope_count = mark;
		if (list) {
			struct node *e = list;
			while (e->next)
				e = e->next;
			e->next = n;
			n = node(S_BLOCK, 0, list, 0);
		}
		return n;
	}
	if (accept("switch")) {
		if (tok != '(' && tok != '[')
			error("( expected", 0);
		return switch_statement();
	}
	if (accept("return")) {
		n = node(S_RET, 0, 0, 0);
		if (tok != ';') {
			n->l = expression();
			if (result_type && result_type->kind != KU0) {
				n->l = convert(n->l, result_type);
				if (result_type->size < 8)
					n->l = cast(n->l, result_type);
			}
		}
		expect_end();
		return n;
	}
	if (is("break") || is("continue")) {
		n = node(is("break") ? S_BREAK : S_CONT, 0, 0, 0);
		next();
		expect_end();
		return n;
	}
	if (accept("goto")) {
		n = node(S_GOTO, 0, 0, 0);
		n->sym = (struct sym *)keep(tok_s);
		next();
		expect_end();
		return n;
	}
	if (accept("try")) {
		n = node(S_TRY, 0, 0, 0);
		has_try = 1;
		waiting++;
		n->sym = temp(array_of(t_u32, 12));
		n->sym->taken = 1;
		n->l = statement();
		more();
		expect("catch");
		n->r = statement();
		waiting--;
		return n;
	}
	if (accept("throw")) {
		struct sym *s = find_global("throw");
		if (tok == ';')
			n = call(s, 0, 1);
		else {
			expect("(");
			n = call(s, 0, 0);
		}
		n = node(S_EXPR, 0, n, 0);
		expect_end();
		return n;
	}
	skip_modifiers(&st, &ex);
	if (accept("auto")) {
		list = 0;
		declaration(0, st, &list);
		return list;
	}
	t = type_named();
	if (t) {
		next();
		list = 0;
		declaration(t, st, &list);
		if (!list)
			return 0;
		return list->next ? node(S_BLOCK, 0, list, 0) : list;
	}
	if (peek_char() == ':' && !find_local(tok_s) && !find_global(tok_s)) {
		n = node(S_LABEL, 0, 0, 0);
		n->sym = (struct sym *)keep(tok_s);
		next();
		done();
		return n;
	}
	n = expression();
	n = node(S_EXPR, 0, repl && !waiting ? n : effect(n), 0);
	expect_end();
	return n;
}
void parse_reset(void)
{
	struct sym **p;

	if (defining) {
		p = &hash[hash_of(defining->name)];
		if (*p == defining)
			*p = defining->next;
		defining = 0;
	}
	waiting = 0;
	started = 0;
}
/* a function starts or a variable is declared: type *name( */
int parse_top(void)
{
	struct type *t, *full;
	struct node *n;
	char name[64];
	int st = 0, ex = 0;

	node_count = scope_count = loop_depth = 0;
	all_locals = 0;
	has_try = 0;
	result_type = 0;
	top_kind = 0;
	defining = 0;
	if (tok == ' ' || !tok)
		next();
	if (tok == T_EOF)
		return 0;
	if (tok == T_ID)
		skip_modifiers(&st, &ex);
	if (is("class") || is("union")) {
		waiting++;
		t = class_definition();
		waiting--;
		if (tok == ';') {
			done();
			return 1;
		}
		if (tok == T_ID || tok == '*') {
			declaration(t, 0, 0);
			return 1;
		}
		error("; expected", 0);
	}
	if (is("auto")) {
		next();
		declaration(0, 0, 0);
		return 1;
	}
	t = type_named();
	if (t) {
		/* look past stars and name for a "(" */
		next();
		full = stars(t);
		if (tok == T_ID) {
			int i;
			for (i = 0; (name[i] = tok_s[i]); i++)
				;
			if (peek_paren()) {
				next();
				next();
				waiting++;
				full = parameters(full);
				waiting--;
				if (tok != ';' && tok != '{')
					error("{ or ; expected", 0);
				function_definition(full, name, ex);
				done();
				return 1;
			}
		}
		started = full;
		declaration(t, ex ? 2 : st, 0);
		return 1;
	}
	n = statement();
	if (n) {
		n->next = 0;
		if (repl && n->op == S_EXPR && n->l->type->kind != KU0) {
			struct type *k = decay(n->l)->type;
			top_kind = k->kind == KCLASS ? 0 : k->kind == KF64 ? 2 : k->kind == KPTR ? 3 : 1;
			if (top_kind) {
				n = node(S_RET, 0, decay(n->l), 0);
			}
		}
		run_nodes(n);
	}
	return 1;
}

void list_names(void (*show)(struct sym *))	/* what was added after the builtins */
{
	int i;

	for (i = first_own; i < sym_count; i++)
		if ((syms[i].kind == SFUNC && syms[i].defined) || syms[i].kind == SGLOBAL || syms[i].kind == SCLASS || syms[i].kind == SDEFINE)
			show(&syms[i]);
}
/* the type names, and the builtins from their prototypes */
void parse_init(void)
{
	static struct { char *name; char kind, uns, size; } basic[] = {
		{ "U0", KU0, 0, 0 }, { "I8", KINT, 0, 1 }, { "U8", KINT, 1, 1 }, { "Bool", KINT, 1, 1 }, { "I16", KINT, 0, 2 },
		{ "U16", KINT, 1, 2 }, { "I32", KINT, 0, 4 }, { "U32", KINT, 1, 4 }, { "I64", KINT, 0, 8 }, { "U64", KINT, 1, 8 },
		{ "F64", KF64, 0, 8 }, { 0, 0, 0, 0 }
	};
	static struct type **known[] = { &t_u0, &t_i8, &t_u8, &t_bool, &t_i16, &t_u16, &t_i32, &t_u32, &t_i64, &t_u64, &t_f64 };
	struct type *t;
	struct sym *s;
	char name[64];
	int i, k, st = 0, ex = 0;

	for (i = 0; basic[i].name; i++) {
		t = new_type(basic[i].kind, basic[i].size, basic[i].size > 4 ? 4 : basic[i].size ? basic[i].size : 1);
		t->uns = basic[i].uns;
		*known[i] = t;
		add_type(basic[i].name, t);
	}
	t_str = pointer_to(t_u8);
	for (i = 0; rt_table[i].name; i++) {
		if (!rt_table[i].proto)
			continue;
		node_count = 0;
		lex_reset();
		lex_push(rt_table[i].proto, "builtin", 1);
		next();
		skip_modifiers(&st, &ex);
		if (is("class")) {
			class_definition();
			continue;
		}
		t = stars(type_named() ? (next(), last_type) : t_u0);
		for (k = 0; (name[k] = tok_s[k]); k++)
			;
		next();
		if (accept("(")) {
			s = add_global(keep(name), SBUILTIN);
			s->type = parameters(t);
		} else {
			s = add_global(keep(name), SGLOBAL);
			s->type = t;
			s->at = AT_RT;
			s->defined = 1;
		}
		s->off = i;
	}
	print_sym = find_global("Print");
	putc_sym = find_global("PutChars");
	memcpy_sym = find_global("MemCpy");
	pow_sym = find_global("Pow");
	lex_reset();
	first_own = sym_count;
	tok = 0;
}
