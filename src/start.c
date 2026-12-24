/* start of a program made with sh4hc -c, on the simulator or anything with write(), read() and exit() */
#include "hc.h"
int read(int fd, void *p, int n);
int write(int fd, void *p, int n);
void exit(int status);
void hc_main(void);

void out_text(char *s, int n) { write(1, s, n); }
int in_char(void) { char c; return read(0, &c, 1) == 1 ? c & 255 : -1; }
I64 hc_millis(void) { static int fake; return fake += 10; }
void hc_sleep(int ms) { (void)ms; }
void hc_exit(int status) { exit(status); }
void hc_uncaught(I64 v)
{
	char b[9];
	int i;

	for (i = 0; i < 8 && (U32)(v >> (8 * i)) & 255; i++)
		b[i] = (char)(v >> (8 * i));
	out_text("Except:'", 8);
	out_text(b, i);
	out_text("'\n", 2);
	exit(1);
}
int main(void) { hc_main(); return 0; }
