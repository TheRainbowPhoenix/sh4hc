/* tokens, #define, #include and conditions */
#include "hc.h"

int tok, tok_len, at_eof, jit, repl, waiting;
I64 tok_v;
char tok_s[TOKEN_MAX];
static char *cur;
static char *file_name = "";
static int line_number;
#define DEPTH 24
static struct { char *cur, *name; int line; struct sym *macro; } stack[DEPTH];
static int depth;
static char text[TEXT_MAX];
static int text_pos;
static char pool_area[POOL_MAX];
static int pool_pos;
static int conditions;
char *hc_line(int more);		/* the next line typed, or 0 */
void hc_error(char *where, int line, char *msg, char *what);

int same(char *a, char *b)
{
	while (*a && *a == *b)
		a++, b++;
	return *a == *b;
}
void *pool(int n)
{
	char *p;
	int i;

	n = (n + 7) & ~7;
	if (pool_pos + n > POOL_MAX)
		error("no room for more names", 0);
	p = pool_area + pool_pos;
	pool_pos += n;
	for (i = 0; i < n; i++)
		p[i] = 0;
	return p;
}
char *keep(char *s)
{
	int n = 0, i;
	char *p;

	while (s[n])
		n++;
	p = pool(n + 1);
	for (i = 0; i < n; i++)
		p[i] = s[i];
	return p;
}
void lex_text_used(int n) { text_pos += n; }
/* a statement was read and nothing of its text is left: use the room again */
void lex_forget(void)
{
	if (!depth && line_ended()) {
		text_pos = 0;
		cur = 0;
	}
}
int pool_used(void) { return pool_pos; }
char *text_space(int *room) { *room = TEXT_MAX - text_pos; return text + text_pos; }

void error(char *msg, char *what)
{
	int d = depth;

	while (d && stack[d - 1].macro) {	/* the line is that of the file */
		d--;
		line_number = stack[d].line;
		file_name = stack[d].name;
	}
	hc_error(file_name, line_number, msg, what);
}
void lex_push(char *s, char *name, int line)
{
	if (depth == DEPTH)
		error("#include or #define nested too deep", 0);
	stack[depth].cur = cur;
	stack[depth].name = file_name;
	stack[depth].line = line_number;
	stack[depth++].macro = 0;
	cur = s;
	file_name = name;
	line_number = line;
}
void lex_reset(void)
{
	cur = 0;
	depth = 0;
	text_pos = 0;
	conditions = 0;
	at_eof = 0;
	file_name = "";
}
/* more text: the one that included this, or another typed line */
static int refill(void)
{
	char *p;
	int n;

	if (depth) {
		depth--;
		cur = stack[depth].cur;
		file_name = stack[depth].name;
		line_number = stack[depth].line;
		return cur || refill();
	}
	if (!repl || at_eof) {
		at_eof = 1;
		return 0;
	}
	p = hc_line(waiting || conditions);
	if (!p) {
		at_eof = 1;
		return 0;
	}
	for (n = 0; p[n]; n++)
		;
	if (text_pos + n + 1 > TEXT_MAX)
		error("too much text", 0);
	cur = text + text_pos;
	for (n = 0; (text[text_pos++] = p[n]); n++)
		;
	line_number++;
	return 1;
}
int peek_char(void) { return cur ? *cur : 0; }
int line_ended(void)
{
	char *p = cur;

	while (p && (*p == ' ' || *p == '\t' || *p == '\r'))
		p++;
	return !depth && (!p || !*p || *p == '\n');
}
int peek_paren(void)
{
	char *p = cur;

	while (p && (*p == ' ' || *p == '\t'))
		p++;
	return p && *p == '(';
}
static int id_char(int c)
{
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c > 126;
}
static int digit(int c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	c |= 32;
	return c >= 'a' && c <= 'f' ? c - 'a' + 10 : 99;
}
static void blanks(void)
{
	while (*cur == ' ' || *cur == '\t' || *cur == '\r')
		cur++;
}
static void word(char *to)
{
	int n = 0;

	blanks();
	while (id_char(*cur & 255) && n < 63)
		to[n++] = *cur++;
	to[n] = 0;
}
static void rest_of_line(void)
{
	while (*cur && *cur != '\n')
		cur++;
}
static int escape(void)
{
	int c = *cur++, v;

	switch (c) {
	case 'n': return '\n';
	case 't': return '\t';
	case 'r': return '\r';
	case 'd': return '$';
	case '0': case '1': case '2': case '3':
		for (v = c - '0'; *cur >= '0' && *cur <= '7'; cur++)
			v = v * 8 + *cur - '0';
		return v & 255;
	case 'a': return 7;
	case 'b': return 8;
	case 'f': return 12;
	case 'v': return 11;
	case 'e': return 27;
	case 'x': case 'X':
		for (v = 0; digit(*cur) < 16; cur++)
			v = v * 16 + digit(*cur);
		return v & 255;
	}
	return c;
}
/* skip to the #else or #endif that belongs here */
static void skip_condition(void)
{
	int level = 0;
	char w[64];

	for (;;) {
		rest_of_line();
		if (!*cur) {
			if (depth || !refill())
				error("#endif missing", 0);
			continue;
		}
		cur++;
		line_number++;
		blanks();
		if (*cur != '#')
			continue;
		cur++;
		word(w);
		if (w[0] == 'i' && w[1] == 'f')
			level++;
		else if (same(w, "endif")) {
			if (!level--) {
				conditions--;
				return;
			}
		} else if (same(w, "else") && !level)
			return;
	}
}
static void condition(int yes)
{
	conditions++;
	if (!yes)
		skip_condition();
}
static void directive(void)
{
	char w[64], name[128], *p;
	int n;
	struct sym *s;

	word(w);
	if (same(w, "define")) {
		word(name);
		blanks();
		for (n = 0; *cur && *cur != '\n' && !(*cur == '/' && cur[1] == '/'); cur++) {
			if (*cur == '\\' && (cur[1] == '\n' || cur[1] == '\r')) {
				rest_of_line();
				if (*cur)
					cur++;
				line_number++;
			}
			if (n < TOKEN_MAX - 1)
				tok_s[n++] = *cur == '\r' ? ' ' : *cur;
		}
		tok_s[n] = 0;
		s = find_global(name);
		if (!s || s->kind != SDEFINE)
			s = add_global(keep(name), SDEFINE);
		s->text = keep(tok_s);
	} else if (same(w, "include")) {
		blanks();
		if (*cur == '"' || *cur == '<')
			cur++;
		for (n = 0; *cur && *cur != '"' && *cur != '>' && *cur != '\n' && n < 127; )
			name[n++] = *cur++;
		name[n] = 0;
		rest_of_line();
		p = hc_read_file(name, &n);
		if (!p) {	/* TempleOS' way: "::/Adam/Net/Socket" is Socket.HC, here without its place */
			for (n = 0, p = name; name[n]; n++)
				if (name[n] == '/')
					p = name + n + 1;
			for (n = 0; p[n]; n++)
				name[n] = p[n];
			name[n] = 0;
			p = hc_read_file(name, &n);
			if (!p) {
				for (n = 0; name[n] && name[n] != '.'; n++)
					;
				if (!name[n] && n < 124) {
					name[n++] = '.';
					name[n++] = 'H';
					name[n++] = 'C';
					name[n] = 0;
					p = hc_read_file(name, &n);
				}
			}
		}
		if (!p)
			error("cannot read the file", name);
		text_pos += n + 1;
		lex_push(p, keep(name), 1);
	} else if (same(w, "ifdef") || same(w, "ifndef")) {
		word(name);
		condition((find_global(name) != 0) == !w[5]);
	} else if (same(w, "ifjit"))
		condition(jit);
	else if (same(w, "ifaot"))
		condition(!jit);
	else if (same(w, "else")) {
		if (!conditions)
			error("#else without #if", 0);
		skip_condition();
	} else if (same(w, "endif")) {
		if (!conditions--)
			error("#endif without #if", 0);
	} else if (same(w, "help_index") || same(w, "help_file") || same(w, "link"))
		rest_of_line();
	else
		error("unknown directive #", w);
}
/* text of a string up to its quote, over as many lines as it takes */
static void string_token(void)
{
	int c;

	tok_len = 0;
	for (;;) {
		while (*cur != '"') {
			if (!*cur) {
				waiting++;
				if (depth || !refill())
					error("string without an end", 0);
				waiting--;
				continue;
			}
			c = *cur++ & 255;
			if (c == '\n')
				line_number++;
			if (c == '\\') {
				if (*cur == '\n') {
					cur++;
					continue;
				}
				c = escape();
			}
			if (tok_len >= TOKEN_MAX - 1)
				error("string too long", 0);
			tok_s[tok_len++] = c;
		}
		cur++;
		/* "a" "b" is one string */
		{
			char *was = cur;
			int lines = 0;
			while (*cur == ' ' || *cur == '\t' || *cur == '\r' || *cur == '\n')
				lines += *cur++ == '\n';
			if (*cur == '"') {
				cur++;
				line_number += lines;
				continue;
			}
			cur = was;
		}
		break;
	}
	tok_s[tok_len] = 0;
	tok = T_STR;
}
static void number(void)
{
	char *p = cur, *end;
	U64 v = 0;
	int radix = 10;

	if (*p == '0' && (p[1] == 'x' || p[1] == 'X'))
		radix = 16, p += 2;
	else if (*p == '0' && (p[1] == 'b' || p[1] == 'B'))
		radix = 2, p += 2;
	for (; digit(*p) < radix; p++)
		v = v * radix + digit(*p);
	if (radix == 10 && ((*p == '.' && p[1] != '.') || ((*p | 32) == 'e' && (digit(p[1]) < 10 || digit(p[2]) < 10)))) {
		tok_v = hc_strtod(cur, &end);
		tok = T_F64;
		cur = end;
		return;
	}
	tok = T_NUM;
	tok_v = v;
	cur = p;
}
void next(void)
{
	static char *signs = "<<=>>=...++--->&&||^^==!=<=>=<<>>+=-=*=/=%=&=|=^=::";
	int c, n, i;
	struct sym *s;

	for (;;) {
		if (!cur || !*cur) {
			if (!refill()) {
				tok = T_EOF;
				tok_s[0] = 0;
				return;
			}
			continue;
		}
		c = *cur & 255;
		if (c == '\n')
			line_number++;
		if (c <= ' ') {
			cur++;
			continue;
		}
		if (c == '/' && cur[1] == '/') {
			rest_of_line();
			continue;
		}
		if (c == '/' && cur[1] == '*') {
			for (cur += 2, n = 1; n; ) {	/* these nest in HolyC */
				if (!*cur) {
					waiting++;
					if (depth || !refill())
						error("comment without an end", 0);
					waiting--;
				} else if (*cur == '*' && cur[1] == '/')
					cur += 2, n--;
				else if (*cur == '/' && cur[1] == '*')
					cur += 2, n++;
				else if (*cur++ == '\n')
					line_number++;
			}
			continue;
		}
		if (c == '#') {
			cur++;
			directive();
			continue;
		}
		break;
	}
	tok_len = 0;
	if ((c >= '0' && c <= '9') || (c == '.' && cur[1] >= '0' && cur[1] <= '9')) {
		tok_s[0] = 0;
		number();
		return;
	}
	if (c == '"') {
		cur++;
		string_token();
		return;
	}
	if (c == '\'') {	/* up to eight characters, the first lowest */
		U64 v = 0;
		cur++;
		for (i = 0; *cur && *cur != '\''; i++) {
			c = *cur++ & 255;
			if (c == '\\')
				c = escape();
			if (i > 7)
				error("more than eight characters", 0);
			v |= (U64)(U32)c << (8 * i);
		}
		if (*cur != '\'')
			error("quote missing", 0);
		cur++;
		tok = T_CHAR;
		tok_len = i;
		tok_v = v;
		tok_s[0] = 0;
		return;
	}
	if (id_char(c)) {
		for (n = 0; id_char(*cur & 255); )
			if (n < 63)
				tok_s[n++] = *cur++;
			else
				error("name too long", 0);
		tok_s[n] = 0;
		tok = T_ID;
		s = find_global(tok_s);
		if (s && s->kind == SDEFINE) {
			for (i = 0; i < depth; i++)
				if (stack[i].macro == s && cur)
					return;	/* not inside itself */
			lex_push(s->text, file_name, line_number);
			stack[depth - 1].macro = s;
			next();
		}
		return;
	}
	for (i = 0; signs[i]; i += n) {
		n = i < 9 ? 3 : 2;
		if (cur[0] == signs[i] && cur[1] == signs[i + 1] && (n == 2 || cur[2] == signs[i + 2]))
			break;
	}
	if (!signs[i])
		n = 1;
	for (i = 0; i < n; i++)
		tok_s[i] = *cur++;
	tok_s[n] = 0;
	tok = tok_s[0];
	if (tok < ' ')
		error("strange character", 0);
}
int is(char *s) { return tok >= T_ID && tok != T_CHAR && same(tok_s, s); }
int accept(char *s)
{
	if (!is(s))
		return 0;
	next();
	return 1;
}
void expect(char *s)
{
	if (!accept(s)) {
		if (tok == T_EOF)
			error("end of text, expected ", s);
		error("expected ", s);
	}
}
