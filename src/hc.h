/* sh4hc: a small HolyC for SH4 (big-endian, no FPU).  One pass per function: source -> tree -> SH4 code.
 * JIT and REPL run the code where it was made; -c writes a relocatable object for shlink.
 * Meant to be compiled by sh4cc; a PC build makes the same objects but cannot run them. */
typedef long long I64;
typedef unsigned long long U64;
typedef unsigned int U32;
typedef unsigned char U8;

/* ---- sizes: everything is static, the whole program stays below 944K ---- */
#define CODE_MAX   (96 * 1024)
#define DATA_MAX   (96 * 1024)
#define POOL_MAX   (64 * 1024)	/* names, types, members, prototypes */
#define NODE_MAX   2500		/* of one function */
#define TEXT_MAX   (64 * 1024)	/* source text held at once */
#define HEAP_MAX   (192 * 1024)	/* MAlloc() */
#define SYM_MAX    1000
#define LOCAL_MAX  200
#define LABEL_MAX  1200
#define BRANCH_MAX 1500
#define RELOC_MAX  2000
#define TOKEN_MAX  2048

/* ---- types ---- */
enum { KU0, KINT, KF64, KPTR, KARR, KCLASS, KFUNC };
struct type {
	char kind, uns, variadic, packed;
	int size, align;
	struct type *base;		/* pointed to, element, result */
	int count;			/* elements, parameters */
	struct sym *members;		/* of a class; parameters of a function */
	struct type *parent;
	struct type *ptr;		/* pointer to this one, once made */
};

/* ---- symbols ---- */
enum { SGLOBAL, SLOCAL, SFUNC, SBUILTIN, SCLASS, SDEFINE, SMEMBER };
enum { AT_NONE, AT_TEXT, AT_DATA, AT_RT };	/* what an address is relative to */
struct sym {
	char *name;
	char kind, at, taken, defined, is_param, has_default, quiet;
	struct type *type;
	int off;			/* in its section, frame or class; index of a builtin */
	int weight, reg;		/* locals: uses, first register or -1 */
	int thunk;			/* builtins: code offset + 1 */
	char *text;			/* of a #define; prototype of a builtin */
	struct node *value;
	struct sym *next;		/* members, parameters; hash chain of globals */
	I64 init;			/* default argument (or string at init) */
	char init_at;
};

/* ---- tree ---- */
enum {
	N_NUM = 1, N_ADDR_OF, N_LVAR, N_GVAR, N_DEREF, N_FUNC, N_STR,
	N_ADD, N_SUB, N_MUL, N_DIV, N_MOD, N_AND, N_OR, N_XOR, N_SHL, N_SHR,
	N_LT, N_LE, N_GT, N_GE, N_EQ, N_NE, N_LAND, N_LOR, N_LXOR, N_NOT, N_BNOT, N_NEG,
	N_ASSIGN, N_COMMA, N_CALL, N_I2F, N_F2I, N_CAST, N_TRY, N_HELP,
	S_EXPR, S_IF, S_FOR, S_DO, S_BLOCK, S_RET, S_BREAK, S_CONT, S_GOTO, S_LABEL,
	S_SWITCH, S_CASE, S_TRY, S_SUB
};
struct node {
	char op, flag, nested;
	struct type *type;
	struct node *l, *r, *x, *next;
	struct sym *sym;
	int off, n;
	I64 v;
};

extern struct type *t_u0, *t_i8, *t_u8, *t_i16, *t_u16, *t_i32, *t_u32, *t_i64, *t_u64, *t_f64, *t_bool, *t_str;

/* lex.c */
enum { T_EOF = 1, T_NUM, T_F64, T_STR, T_ID, T_CHAR };
extern int tok, tok_len, at_eof;
extern I64 tok_v;
extern char tok_s[TOKEN_MAX];
void next(void);
int is(char *s);			/* the token is this word or sign */
int accept(char *s);
void expect(char *s);
void error(char *msg, char *what);
void lex_push(char *text, char *name, int line);
void lex_reset(void);
int same(char *a, char *b);
extern int jit, repl, waiting;	/* waiting: in the middle of something, for the prompt */
void lex_text_used(int n);
void lex_forget(void);
char *keep(char *s);
void *pool(int n);
int peek_char(void);
int peek_paren(void);
int line_ended(void);	/* nothing more on the typed line */

/* parse.c */
void parse_init(void);
int parse_top(void);			/* one declaration or statement; 0 at the end */
struct sym *find_global(char *name);
struct sym *add_global(char *name, int kind);
int builtin_code(struct sym *s);	/* its thunk */

/* gen.c */
extern U8 *code, *data;
extern int code_pos, data_pos;
struct function { struct type *type; struct sym *params; struct sym *locals; struct node *body; int has_try; };
int gen_function(struct function *f);	/* its offset in code */
void add_reloc(int section, int pos, int at, int off);
void resolve(struct sym *s);	/* it has a place now */
void put32(U8 *p, U32 v);
U32 get32(U8 *p);
void run_code(int start, int ends);	/* a top-level statement: now, or by _hc_main */
int fits(struct node *n);
int write_object(char *path);
void data_room(int n);
extern int top_kind;			/* what a statement leaves for "ans" */

/* rt.c: what compiled code calls */
struct rt { char *name; void *address; char *proto; };
extern struct rt rt_table[];
int rt_find(char *name);
void hc_dtoa(U64 v, int prec, int conv, char *out);
U64 hc_strtod(char *s, char **end);
U64 hc_itod(I64 v);
U64 hc_utod(U64 v);
I64 hc_dtoi(U64 v);
U64 hc_dadd(U64 a, U64 b);
U64 hc_dsub(U64 a, U64 b);
U64 hc_dmul(U64 a, U64 b);
U64 hc_ddiv(U64 a, U64 b);
int hc_dlt(U64 a, U64 b);
int hc_dle(U64 a, U64 b);
int hc_deq(U64 a, U64 b);
void out_text(char *s, int n);		/* console */
int in_char(void);
void hc_exit(int status);
extern char *hc_read_file(char *path, int *size);	/* into the text buffer, or 0 */
