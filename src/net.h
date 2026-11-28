/*
 * ApolloRadio - TCP/TLS/HTTP client.
 *
 * bsdsocket.library and AmiSSL bases are per task on AmigaOS, so every
 * process that talks to the network owns a NetCtx, reachable through
 * tc_UserData. The library-base macros used by the inline stubs resolve
 * through that pointer (see net.c), so several processes can use the
 * network at the same time.
 *
 * All sockets are non-blocking; every wait also listens to the task's
 * "abort" signals so a Stop/Quit from the GUI is honoured immediately.
 */
#ifndef APOLLORADIO_NET_H
#define APOLLORADIO_NET_H

#include <exec/types.h>

typedef struct NetCtx {
    struct Library *socketBase;
    struct Library *amisslMasterBase;
    struct Library *amisslBase;
    struct Library *amisslExtBase;
    void  *sslCtx;
    LONG   errnoVal;
    ULONG  abortMask;                       /* signals that interrupt waits */
    BOOL (*abortFn)(void *data);            /* TRUE = abort the operation */
    void  *abortData;
    char   error[160];                      /* last error, human readable */
} NetCtx;

typedef struct NetConn {
    LONG  sock;
    void *ssl;
    BOOL  eof;
    UBYTE *pre;          /* bytes already read past the HTTP header */
    LONG  preLen, prePos;
} NetConn;

typedef struct HttpResp {
    LONG status;
    LONG contentLength;      /* -1 if unknown */
    LONG icyMetaInt;         /* 0 if none */
    LONG icyBitrate;
    char contentType[64];
    char icyName[128];
    char location[1024];
    char finalUrl[1024];
} HttpResp;

/* Results < 0 from read functions */
#define NET_ERROR      -1
#define NET_WOULDBLOCK -2
#define NET_ABORTED    -3
#define NET_TIMEOUT    -4

BOOL     net_task_init(NetCtx *ctx);       /* opens bsdsocket for calling task */
BOOL     net_task_init_tls(NetCtx *ctx);   /* lazily opens AmiSSL */
void     net_task_cleanup(NetCtx *ctx);
NetCtx  *net_ctx(void);

NetConn *net_connect(const char *host, LONG port, BOOL tls, LONG timeoutMs);
void     net_close(NetConn *c);
LONG     net_read(NetConn *c, void *buf, LONG len, LONG timeoutMs);
LONG     net_read_nowait(NetConn *c, void *buf, LONG len);
BOOL     net_write_all(NetConn *c, const void *buf, LONG len, LONG timeoutMs);
/* Waits for readable data or any of *sigs (in: mask, out: received).
 * Returns >0 readable, 0 timeout / signal, <0 error. */
LONG     net_wait(NetConn *c, ULONG *sigs, LONG timeoutMs);
/* Timed wait for signals only (no sockets). */
LONG     net_wait_sigs(ULONG *sigs, LONG timeoutMs);

BOOL     url_split(const char *url, BOOL *tls, char *host, LONG hostSize, LONG *port, char *path, LONG pathSize);

/* GET with redirects. extraHeaders may be NULL (each line must end in \r\n). */
NetConn *http_get(const char *url, const char *extraHeaders, HttpResp *resp, LONG timeoutMs);

#endif
