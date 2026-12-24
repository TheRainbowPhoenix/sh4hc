/* sh4hc as a module of cITRON (holyc.hh3): the connection is the console, the device's files are the files */
#include "hc.h"
#include "citron_api.h"

int hc_compile(char *file, int prompt);
void say(char *s);
static struct citron_api *citron;
#define STACK 49152
static U32 stack[STACK / 4];
#define PTR(v) ((char *)(U32)(v))

void out_text(char *s, int n) { citron->write(s, n); }
int in_char(void) { return citron->read(); }
I64 hc_millis(void) { return (U64)citron->millis(); }
void hc_sleep(int ms) { citron->sleep(ms); }
void hc_leave(int status) { citron->exit(status); }
void hc_sync(U8 *from, U8 *to) { if (from < to) citron->sync((unsigned)from & ~31, (unsigned)to); }
int hc_load(char *path, char *to, int room) { return citron->load(path, to, room); }
char *hc_prompt(int more)
{
	static char line[1024];
	int n = 0, c;

	out_text(more ? "+ " : "> ", 2);
	while ((c = in_char()) >= 0 && c != '\n' && c != 4)
		if (c != '\r' && n < 1022)
			line[n++] = c;
	if (c < 0 || c == 4)
		return 0;
	line[n++] = '\n';
	line[n] = 0;
	return line;
}
I64 hcl_NetListen(I64 *a) { return citron->listen((int)a[0]); }
I64 hcl_NetAccept(I64 *a) { (void)a; return citron->accept(); }
I64 hcl_NetConnect(I64 *a) { return citron->connect(PTR(a[0]), (int)a[1]); }
I64 hcl_NetSend(I64 *a) { return citron->send(PTR(a[0]), (int)a[1]); }
I64 hcl_NetRecv(I64 *a) { return citron->recv(PTR(a[0]), (int)a[1]); }
I64 hcl_NetClose(I64 *a) { (void)a; citron->close(); return 0; }

static void body(void)
{
	jit = 1;
	say("sh4hc: HolyC for SH4, compiled by sh4cc.  Who; MemRep; Uf(\"name\"); #include \"file.HC\"\n");
	hc_compile(0, 1);
	citron->exit(0);
}
/* a task's stack is short; the program gets one of its own and does not come back */
__asm__ static void on_stack(void (*f)(void), U32 *top)
{
	"	mov r5,r15"
	"	jsr @r4"
	"	nop"
}
int _start(int argc, char **argv, char **envp)
{
	char *e, *key = "CITRON_API=";
	unsigned v;
	int i;

	(void)argc;
	(void)argv;
	for (; envp && *envp; envp++) {
		for (i = 0; key[i] && (*envp)[i] == key[i]; i++)
			;
		if (key[i])
			continue;
		for (v = 0, e = *envp + i; *e; e++)
			v = v << 4 | (*e <= '9' ? *e - '0' : *e - 'a' + 10);
		citron = (struct citron_api *)v;
	}
	if (!citron || citron->version != CITRON_API_VERSION)
		return 2;
	on_stack(body, stack + STACK / 4 - 4);
	return 0;
}
