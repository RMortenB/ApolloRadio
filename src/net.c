/*
 * ApolloRadio - TCP/TLS/HTTP client with per-task library bases.
 */

/* Library bases are per task: resolve them through the task's NetCtx. */
#define BSDSOCKET_BASE_NAME    (net_ctx()->socketBase)
#define AMISSL_BASE_NAME       (net_ctx()->amisslBase)
#define AMISSLEXT_BASE_NAME    (net_ctx()->amisslExtBase)
#define AMISSLMASTER_BASE_NAME (net_ctx()->amisslMasterBase)

#include "net.h"

#include <proto/exec.h>
#include <proto/dos.h>
#include <exec/memory.h>
#include <dos/dos.h>
#include <proto/socket.h>
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <sys/filio.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>

#include <proto/amissl.h>
#include <proto/amisslmaster.h>
#include <libraries/amisslmaster.h>
#include <libraries/amissl.h>
#include <amissl/amissl.h>
#include <openssl/ssl.h>
#include <openssl/err.h>

#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "util.h"
#include "version.h"

#define E_WOULDBLOCK 35
#define E_INPROGRESS 36
#define E_INTR       4

#define USER_AGENT APP_NAME "/" APP_VERSION " (AmigaOS; Apollo 68080)"

NetCtx *net_ctx(void)
{
    return (NetCtx *)FindTask(NULL)->tc_UserData;
}

static void set_error(const char *msg)
{
    NetCtx *ctx = net_ctx();
    if (ctx)
        str_copy(ctx->error, msg, sizeof(ctx->error));
}

static ULONG now_ms(void)
{
    struct DateStamp ds;
    DateStamp(&ds);
    return ((ULONG)ds.ds_Days * 86400UL + (ULONG)ds.ds_Minute * 60UL) * 1000UL +
           (ULONG)ds.ds_Tick * (1000UL / TICKS_PER_SECOND);
}

BOOL net_task_init(NetCtx *ctx)
{
    FindTask(NULL)->tc_UserData = ctx;
    ctx->socketBase = OpenLibrary((STRPTR)"bsdsocket.library", 4);
    if (!ctx->socketBase) {
        set_error("No TCP/IP stack (bsdsocket.library) running");
        return FALSE;
    }
    return TRUE;
}

BOOL net_task_init_tls(NetCtx *ctx)
{
    SSL_CTX *sc;
    if (ctx->sslCtx)
        return TRUE;
    if (!ctx->socketBase)
        return FALSE;
    if (!ctx->amisslMasterBase) {
        ctx->amisslMasterBase = OpenLibrary((STRPTR)"amisslmaster.library", AMISSLMASTER_MIN_VERSION);
        if (!ctx->amisslMasterBase) {
            set_error("HTTPS needs AmiSSL 5 (amisslmaster.library)");
            return FALSE;
        }
    }
    if (!ctx->amisslBase) {
        if (OpenAmiSSLTags(AMISSL_V3xx,
                           AmiSSL_UsesOpenSSLStructs, TRUE,
                           AmiSSL_GetAmiSSLBase, (ULONG)&ctx->amisslBase,
                           AmiSSL_GetAmiSSLExtBase, (ULONG)&ctx->amisslExtBase,
                           AmiSSL_SocketBase, (ULONG)ctx->socketBase,
                           AmiSSL_ErrNoPtr, (ULONG)&ctx->errnoVal,
                           TAG_DONE) != 0) {
            ctx->amisslBase = NULL;
            set_error("Could not initialise AmiSSL");
            return FALSE;
        }
    }
    OPENSSL_init_ssl(OPENSSL_INIT_SSL_DEFAULT, NULL);
    sc = SSL_CTX_new(TLS_client_method());
    if (!sc) {
        set_error("Could not create TLS context");
        return FALSE;
    }
    /* Radio streams carry no secrets and many hosts have odd certificate
     * chains; a missing CA bundle or wrong clock must not stop the music. */
    SSL_CTX_set_verify(sc, SSL_VERIFY_NONE, NULL);
    /* Prefer ChaCha20-Poly1305: without AES instructions it decrypts about
     * 2.5x faster than AES-GCM on the 68080 (0.9 vs 2.2 ms per KB). */
    SSL_CTX_set_ciphersuites(sc, "TLS_CHACHA20_POLY1305_SHA256:TLS_AES_128_GCM_SHA256:TLS_AES_256_GCM_SHA384");
    SSL_CTX_set_cipher_list(sc, "ECDHE-ECDSA-CHACHA20-POLY1305:ECDHE-RSA-CHACHA20-POLY1305:"
                                "DHE-RSA-CHACHA20-POLY1305:DEFAULT");
    ctx->sslCtx = sc;
    return TRUE;
}

void net_task_cleanup(NetCtx *ctx)
{
    if (ctx->sslCtx) {
        SSL_CTX_free((SSL_CTX *)ctx->sslCtx);
        ctx->sslCtx = NULL;
    }
    if (ctx->amisslBase) {
        CloseAmiSSL();
        ctx->amisslBase = NULL;
        ctx->amisslExtBase = NULL;
    }
    if (ctx->amisslMasterBase) {
        CloseLibrary(ctx->amisslMasterBase);
        ctx->amisslMasterBase = NULL;
    }
    if (ctx->socketBase) {
        CloseLibrary(ctx->socketBase);
        ctx->socketBase = NULL;
    }
    FindTask(NULL)->tc_UserData = NULL;
}

/* ------------------------------------------------------------------ */
/* Waiting                                                            */
/* ------------------------------------------------------------------ */

/* Waits until the socket is readable/writable. Honors abort signals. */
static LONG wait_sock(NetConn *c, BOOL forWrite, ULONG deadline)
{
    NetCtx *ctx = net_ctx();
    for (;;) {
        fd_set fds;
        struct timeval tv;
        ULONG sigs = ctx->abortMask;
        ULONG now = now_ms();
        LONG left = (LONG)(deadline - now), n;

        if (left <= 0) {
            set_error("Connection timed out");
            return NET_TIMEOUT;
        }
        FD_ZERO(&fds);
        FD_SET(c->sock, &fds);
        tv.tv_sec = left / 1000;
        tv.tv_usec = (left % 1000) * 1000;
        n = WaitSelect(c->sock + 1, forWrite ? NULL : &fds, forWrite ? &fds : NULL, NULL, &tv, &sigs);
        if (sigs & ctx->abortMask) {
            if (ctx->abortFn && ctx->abortFn(ctx->abortData)) {
                set_error("Aborted");
                return NET_ABORTED;
            }
        }
        if (n > 0)
            return n;
        if (n < 0 && Errno() != E_INTR) {
            set_error("Network wait failed");
            return NET_ERROR;
        }
    }
}

LONG net_wait(NetConn *c, ULONG *sigs, LONG timeoutMs)
{
    fd_set fds;
    struct timeval tv;
    LONG n;

    if (c->prePos < c->preLen)
        return 1;
    if (c->ssl && SSL_pending((SSL *)c->ssl) > 0)
        return 1;
    FD_ZERO(&fds);
    FD_SET(c->sock, &fds);
    tv.tv_sec = timeoutMs / 1000;
    tv.tv_usec = (timeoutMs % 1000) * 1000;
    n = WaitSelect(c->sock + 1, &fds, NULL, NULL, &tv, sigs);
    if (n < 0 && Errno() == E_INTR)
        n = 0;
    return n;
}

LONG net_wait_sigs(ULONG *sigs, LONG timeoutMs)
{
    struct timeval tv;
    LONG n;
    tv.tv_sec = timeoutMs / 1000;
    tv.tv_usec = (timeoutMs % 1000) * 1000;
    n = WaitSelect(0, NULL, NULL, NULL, &tv, sigs);
    return n < 0 ? 0 : n;
}

/* ------------------------------------------------------------------ */
/* Connect                                                            */
/* ------------------------------------------------------------------ */

NetConn *net_connect(const char *host, LONG port, BOOL tls, LONG timeoutMs)
{
    NetCtx *ctx = net_ctx();
    NetConn *c;
    struct sockaddr_in sa;
    struct hostent *he;
    ULONG deadline = now_ms() + timeoutMs;
    LONG one = 1, r;
    char msg[160];

    if (tls && !net_task_init_tls(ctx))
        return NULL;

    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    sa.sin_addr.s_addr = inet_addr((STRPTR)host);
    if (sa.sin_addr.s_addr == (ULONG)-1 || sa.sin_addr.s_addr == 0) {
        he = gethostbyname((STRPTR)host);
        if (!he || !he->h_addr_list || !he->h_addr_list[0]) {
            sprintf(msg, "Unknown host %.100s", host);
            set_error(msg);
            return NULL;
        }
        CopyMem(he->h_addr_list[0], &sa.sin_addr, 4);
    }

    c = AllocVec(sizeof(NetConn), MEMF_ANY | MEMF_CLEAR);
    if (!c)
        return NULL;
    c->sock = socket(AF_INET, SOCK_STREAM, 0);
    if (c->sock < 0) {
        set_error("Could not create socket");
        FreeVec(c);
        return NULL;
    }
    IoctlSocket(c->sock, FIONBIO, (char *)&one);
    {
        LONG rcv = 64 * 1024;
        setsockopt(c->sock, SOL_SOCKET, SO_RCVBUF, &rcv, sizeof(rcv));
    }

    r = connect(c->sock, (struct sockaddr *)&sa, sizeof(sa));
    if (r < 0) {
        LONG e = Errno();
        if (e != E_INPROGRESS && e != E_WOULDBLOCK) {
            sprintf(msg, "Could not connect to %.100s", host);
            set_error(msg);
            goto fail;
        }
        if (wait_sock(c, TRUE, deadline) <= 0)
            goto fail;
        {
            LONG err = 0;
            socklen_t len = sizeof(err);
            getsockopt(c->sock, SOL_SOCKET, SO_ERROR, &err, &len);
            if (err) {
                sprintf(msg, "Connection to %.100s refused", host);
                set_error(msg);
                goto fail;
            }
        }
    }

    if (tls) {
        SSL *ssl = SSL_new((SSL_CTX *)ctx->sslCtx);
        if (!ssl) {
            set_error("TLS setup failed");
            goto fail;
        }
        c->ssl = ssl;
        SSL_set_fd(ssl, c->sock);
        SSL_set_tlsext_host_name(ssl, (char *)host);
        for (;;) {
            LONG rc = SSL_connect(ssl), err;
            if (rc == 1)
                break;
            err = SSL_get_error(ssl, rc);
            if (err == SSL_ERROR_WANT_READ) {
                if (wait_sock(c, FALSE, deadline) <= 0)
                    goto fail;
            } else if (err == SSL_ERROR_WANT_WRITE) {
                if (wait_sock(c, TRUE, deadline) <= 0)
                    goto fail;
            } else {
                sprintf(msg, "TLS handshake with %.100s failed", host);
                set_error(msg);
                goto fail;
            }
        }
    }
    return c;

fail:
    net_close(c);
    return NULL;
}

void net_close(NetConn *c)
{
    if (!c)
        return;
    if (c->ssl) {
        SSL_free((SSL *)c->ssl);
        c->ssl = NULL;
    }
    if (c->sock >= 0)
        CloseSocket(c->sock);
    if (c->pre)
        FreeVec(c->pre);
    FreeVec(c);
}

/* ------------------------------------------------------------------ */
/* Reading and writing                                                */
/* ------------------------------------------------------------------ */

LONG net_read_nowait(NetConn *c, void *buf, LONG len)
{
    LONG n;
    if (c->prePos < c->preLen) {
        n = c->preLen - c->prePos;
        if (n > len)
            n = len;
        CopyMem(c->pre + c->prePos, buf, n);
        c->prePos += n;
        return n;
    }
    if (c->eof)
        return 0;
    if (c->ssl) {
        SSL *ssl = (SSL *)c->ssl;
        LONG err;
        n = SSL_read(ssl, buf, len);
        if (n > 0)
            return n;
        err = SSL_get_error(ssl, n);
        if (err == SSL_ERROR_WANT_READ || err == SSL_ERROR_WANT_WRITE)
            return NET_WOULDBLOCK;
        if (err == SSL_ERROR_ZERO_RETURN || (err == SSL_ERROR_SYSCALL && n == 0)) {
            c->eof = TRUE;
            return 0;
        }
        set_error("TLS read error");
        return NET_ERROR;
    }
    n = recv(c->sock, buf, len, 0);
    if (n > 0)
        return n;
    if (n == 0) {
        c->eof = TRUE;
        return 0;
    }
    if (Errno() == E_WOULDBLOCK || Errno() == E_INTR)
        return NET_WOULDBLOCK;
    set_error("Network read error");
    return NET_ERROR;
}

LONG net_read(NetConn *c, void *buf, LONG len, LONG timeoutMs)
{
    ULONG deadline = now_ms() + timeoutMs;
    for (;;) {
        LONG n = net_read_nowait(c, buf, len);
        if (n != NET_WOULDBLOCK)
            return n;
        n = wait_sock(c, FALSE, deadline);
        if (n <= 0)
            return n == 0 ? NET_TIMEOUT : n;
    }
}

BOOL net_write_all(NetConn *c, const void *buf, LONG len, LONG timeoutMs)
{
    const UBYTE *p = buf;
    ULONG deadline = now_ms() + timeoutMs;
    while (len > 0) {
        LONG n;
        if (c->ssl) {
            n = SSL_write((SSL *)c->ssl, p, len);
            if (n <= 0) {
                LONG err = SSL_get_error((SSL *)c->ssl, n);
                if (err == SSL_ERROR_WANT_READ) {
                    if (wait_sock(c, FALSE, deadline) <= 0)
                        return FALSE;
                    continue;
                }
                if (err == SSL_ERROR_WANT_WRITE) {
                    if (wait_sock(c, TRUE, deadline) <= 0)
                        return FALSE;
                    continue;
                }
                set_error("TLS write error");
                return FALSE;
            }
        } else {
            n = send(c->sock, (APTR)p, len, 0);
            if (n < 0) {
                if (Errno() == E_WOULDBLOCK || Errno() == E_INTR) {
                    if (wait_sock(c, TRUE, deadline) <= 0)
                        return FALSE;
                    continue;
                }
                set_error("Network write error");
                return FALSE;
            }
        }
        p += n;
        len -= n;
    }
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* HTTP                                                               */
/* ------------------------------------------------------------------ */

BOOL url_split(const char *url, BOOL *tls, char *host, LONG hostSize, LONG *port, char *path, LONG pathSize)
{
    const char *p = url, *h, *e;
    LONG hl;

    while (*p == ' ')
        p++;
    if (str_nicmp(p, "http://", 7) == 0) {
        *tls = FALSE;
        *port = 80;
        p += 7;
    } else if (str_nicmp(p, "https://", 8) == 0) {
        *tls = TRUE;
        *port = 443;
        p += 8;
    } else
        return FALSE;

    h = p;
    /* skip user:pass@ */
    for (e = h; *e && *e != '/' && *e != '?'; e++)
        if (*e == '@')
            h = e + 1;
    p = h;
    while (*p && *p != ':' && *p != '/' && *p != '?')
        p++;
    hl = p - h;
    if (hl <= 0 || hl >= hostSize)
        return FALSE;
    CopyMem((APTR)h, host, hl);
    host[hl] = 0;
    if (*p == ':') {
        *port = atol(p + 1);
        while (*p && *p != '/' && *p != '?')
            p++;
    }
    if (*p == '/')
        str_copy(path, p, pathSize);
    else {
        str_copy(path, "/", pathSize);
        str_append(path, p, pathSize);
    }
    /* trim trailing whitespace from path */
    {
        LONG l = str_len(path);
        while (l > 0 && (path[l - 1] == ' ' || path[l - 1] == '\r' || path[l - 1] == '\n'))
            path[--l] = 0;
    }
    return *port > 0 && *port < 65536;
}

static const char *hdr_value(const char *line, const char *name)
{
    LONG l = str_len(name);
    if (str_nicmp(line, name, l) == 0 && line[l] == ':') {
        line += l + 1;
        while (*line == ' ' || *line == '\t')
            line++;
        return line;
    }
    return NULL;
}

static BOOL parse_headers(char *hdr, HttpResp *resp)
{
    char *line = hdr, *next;
    BOOL first = TRUE;

    while (line && *line) {
        const char *v;
        next = line;
        while (*next && *next != '\n')
            next++;
        if (*next)
            *next++ = 0;
        else
            next = NULL;
        {
            LONG l = str_len(line);
            if (l && line[l - 1] == '\r')
                line[l - 1] = 0;
        }
        if (first) {
            char *sp = strchr(line, ' ');
            first = FALSE;
            if (str_nicmp(line, "HTTP/", 5) != 0 && str_nicmp(line, "ICY", 3) != 0)
                return FALSE;
            if (!sp)
                return FALSE;
            resp->status = atol(sp + 1);
        } else if ((v = hdr_value(line, "content-type")))
            str_copy(resp->contentType, v, sizeof(resp->contentType));
        else if ((v = hdr_value(line, "content-length")))
            resp->contentLength = atol(v);
        else if ((v = hdr_value(line, "icy-metaint")))
            resp->icyMetaInt = atol(v);
        else if ((v = hdr_value(line, "icy-br")))
            resp->icyBitrate = atol(v);
        else if ((v = hdr_value(line, "icy-name"))) {
            if (utf8_is_valid(v, str_len(v)))
                utf8_to_latin1(resp->icyName, sizeof(resp->icyName), v, str_len(v));
            else
                str_copy(resp->icyName, v, sizeof(resp->icyName));
        } else if ((v = hdr_value(line, "location")))
            str_copy(resp->location, v, sizeof(resp->location));
        line = next;
    }
    str_lower(resp->contentType);
    return TRUE;
}

#define HDR_MAX 8192

static NetConn *http_get_once(const char *url, const char *extra, HttpResp *resp, LONG timeoutMs)
{
    BOOL tls;
    char host[256], *path, *req, *hdr;
    LONG port, hlen = 0, i;
    NetConn *c = NULL;
    BOOL done = FALSE;

    path = AllocVec(1024 + 2048 + HDR_MAX + 1, MEMF_ANY);
    if (!path)
        return NULL;
    req = path + 1024;
    hdr = req + 2048;

    if (!url_split(url, &tls, host, sizeof(host), &port, path, 1024)) {
        set_error("Unsupported URL");
        goto out;
    }
    c = net_connect(host, port, tls, timeoutMs);
    if (!c)
        goto out;

    sprintf(req, "GET %s HTTP/1.0\r\nHost: %s", path, host);
    if ((tls && port != 443) || (!tls && port != 80))
        sprintf(req + str_len(req), ":%ld", (long)port);
    str_append(req, "\r\nUser-Agent: " USER_AGENT "\r\nAccept: */*\r\n", 2048);
    if (extra)
        str_append(req, extra, 2048);
    str_append(req, "Connection: close\r\n\r\n", 2048);
    if (!net_write_all(c, req, str_len(req), timeoutMs))
        goto fail;

    /* read until end of header */
    while (!done) {
        LONG n;
        if (hlen >= HDR_MAX) {
            set_error("HTTP header too large");
            goto fail;
        }
        n = net_read(c, hdr + hlen, HDR_MAX - hlen, timeoutMs);
        if (n <= 0) {
            if (n == 0)
                set_error("Server closed the connection");
            goto fail;
        }
        hlen += n;
        for (i = 0; i + 1 < hlen; i++) {
            if (hdr[i] == '\n' && (hdr[i + 1] == '\n' ||
                                   (hdr[i + 1] == '\r' && i + 2 < hlen && hdr[i + 2] == '\n'))) {
                LONG bodyStart = i + (hdr[i + 1] == '\n' ? 2 : 3);
                if (bodyStart < hlen) {
                    c->preLen = hlen - bodyStart;
                    c->pre = AllocVec(c->preLen, MEMF_ANY);
                    if (!c->pre)
                        goto fail;
                    CopyMem(hdr + bodyStart, c->pre, c->preLen);
                }
                hdr[i + 1] = 0;
                done = TRUE;
                break;
            }
        }
    }
    hdr[hlen < HDR_MAX ? hlen : HDR_MAX] = 0;
    if (!parse_headers(hdr, resp)) {
        set_error("Not an HTTP server");
        goto fail;
    }
    goto out;

fail:
    net_close(c);
    c = NULL;
out:
    FreeVec(path);
    return c;
}

NetConn *http_get(const char *url, const char *extra, HttpResp *resp, LONG timeoutMs)
{
    char *cur = AllocVec(1024, MEMF_ANY);
    LONG redirects;
    NetConn *c = NULL;

    if (!cur)
        return NULL;
    str_copy(cur, url, 1024);
    for (redirects = 0; redirects < 6; redirects++) {
        memset(resp, 0, sizeof(*resp));
        resp->contentLength = -1;
        c = http_get_once(cur, extra, resp, timeoutMs);
        if (!c)
            break;
        if (resp->status >= 300 && resp->status < 400 && resp->location[0]) {
            net_close(c);
            c = NULL;
            if (resp->location[0] == '/') {
                /* relative redirect: keep scheme://host:port */
                char *p = strstr(cur, "://");
                if (p) {
                    p = strchr(p + 3, '/');
                    if (p)
                        *p = 0;
                }
                str_append(cur, resp->location, 1024);
            } else
                str_copy(cur, resp->location, 1024);
            continue;
        }
        if (resp->status >= 400) {
            char msg[64];
            sprintf(msg, "Server error (HTTP %ld)", (long)resp->status);
            set_error(msg);
            net_close(c);
            c = NULL;
        }
        break;
    }
    if (redirects == 6)
        set_error("Too many redirects");
    if (c)
        str_copy(resp->finalUrl, cur, sizeof(resp->finalUrl));
    FreeVec(cur);
    return c;
}
