// The socket calls that Shrine's programs make, on this system's one connection
#define AF_INET 2
#define SOCK_STREAM 1
#define INADDR_ANY 0
class in_addr { U32 s_addr; };
class sockaddr_in { I16 sin_family; U16 sin_port; in_addr sin_addr; };
I64 sock_port = 0;
U8 *sock_text = NULL;

U0 SocketInit() {}
U16 htons(U16 n) { return n; }		// big-endian already
I64 socket(I64 domain, I64 type) { if (domain != AF_INET || type != SOCK_STREAM) return -1; return 3; }
I64 inet_aton(U8 *text, in_addr *a) { sock_text = text; a->s_addr = 1; return 1; }
I64 bind(I64 sock, sockaddr_in *a, I64 len) { sock_port = a->sin_port; return 0; }
I64 listen(I64 sock, I64 backlog) { return NetListen(sock_port); }
I64 accept(I64 sock, U0 *a, U0 *len) { if (NetAccept < 0) return -1; return 4; }
I64 connect(I64 sock, sockaddr_in *a, I64 len) { return NetConnect(sock_text, a->sin_port); }
I64 recv(I64 sock, U8 *buf, I64 size, I64 flags) { return NetRecv(buf, size); }
I64 send(I64 sock, U8 *buf, I64 len, I64 flags) { return NetSend(buf, len); }
U0 close(I64 sock) { if (sock == 4 || sock == 3) NetClose; }
