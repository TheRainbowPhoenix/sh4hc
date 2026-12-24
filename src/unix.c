/* a program with files and a console: on the PC, and on the SH4 simulator */
#include "hc.h"

int open(char *path, int flags, int mode);
int read(int fd, void *p, int n);
int write(int fd, void *p, int n);
int close(int fd);
void exit(int status);
int hc_compile(char *file, int prompt);
void say(char *s);

void out_text(char *s, int n) { write(1, s, n); }
int in_char(void) { char c; return read(0, &c, 1) == 1 ? c & 255 : -1; }
I64 hc_millis(void) { static int fake; return fake += 10; }
void hc_sleep(int ms) { (void)ms; }
void hc_leave(int status) { exit(status); }
int hc_load(char *path, char *to, int room)
{
	int fd = open(path, 0, 0), n, k = 0;

	if (fd < 0)
		return -1;
	while (k < room && (n = read(fd, to + k, room - k)) > 0)
		k += n;
	close(fd);
	return k;
}
char *hc_prompt(int more)
{
	static char line[1024];
	int n = 0, c;

	out_text(more ? "+ " : "> ", 2);
	while ((c = in_char()) >= 0 && c != '\n')
		if (n < 1022)
			line[n++] = c;
	if (c < 0 && !n)
		return 0;
	line[n++] = '\n';
	line[n] = 0;
	return line;
}
#ifdef __SH4CC__
void hc_sync(U8 *from, U8 *to) { (void)from; (void)to; }	/* the simulator has no caches */
#else
void hc_sync(U8 *from, U8 *to) { (void)from; (void)to; }
int hc_save(U32 *b) { (void)b; return 0; }
#endif
int main(int argc, char **argv)
{
	char *file = 0, *out = 0;
	int i, compile = 0;

	for (i = 1; i < argc; i++)
		if (same(argv[i], "-c"))
			compile = 1;
		else if (same(argv[i], "-o") && i + 1 < argc)
			out = argv[++i];
		else
			file = argv[i];
#ifndef __SH4CC__
	if (!compile) {
		say("usage: sh4hc -c file.HC -o file.o   (running and the prompt need an SH4)\n");
		return 2;
	}
#endif
	if (compile && (!file || !out)) {
		say("usage: sh4hc [-c file.HC -o file.o | file.HC]\n");
		return 2;
	}
	jit = !compile;
	if (hc_compile(file, !file))
		return 1;
	if (compile && !write_object(out)) {
		say("cannot write the object\n");
		return 1;
	}
	return 0;
}
