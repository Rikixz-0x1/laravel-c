#include "lc/server.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <pthread.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <unistd.h>

#define LC_MAX_HEADER  65536
#define LC_DEFAULT_MAX_BODY (2 * 1024 * 1024)
#define LC_CONN_START  8192

typedef struct {
    char  *data;
    size_t len;
    size_t cap;
} conn_buf;

typedef struct {
    lc_app          *app;
    lc_server_config cfg;
    int              listen_fd;
} server_ctx;

typedef struct {
    server_ctx *ctx;
    int         fd;
} conn_arg;

static volatile sig_atomic_t g_running = 1;
static long g_active = 0;

static void on_signal(int sig)
{
    (void)sig;
    g_running = 0;
}

static int conn_reserve(conn_buf *b, size_t extra)
{
    size_t need = b->len + extra;
    if (need <= b->cap) return 0;
    size_t cap = b->cap ? b->cap : LC_CONN_START;
    while (cap < need) cap *= 2;
    char *next = realloc(b->data, cap);
    if (!next) return -1;
    b->data = next;
    b->cap = cap;
    return 0;
}

/* Reads at least `want` bytes into the buffer. Returns bytes added, 0 on EOF,
   -1 on error/timeout. */
static ssize_t conn_fill(conn_buf *b, int fd, size_t want)
{
    size_t added = 0;
    while (b->len < want) {
        if (conn_reserve(b, 4096) < 0) return -1;
        size_t space = b->cap - b->len;
        if (space > 65536) space = 65536;
        ssize_t n = recv(fd, b->data + b->len, space, 0);
        if (n > 0) {
            b->len += (size_t)n;
            added += (size_t)n;
            continue;
        }
        if (n == 0) return added ? (ssize_t)added : 0;
        if (errno == EINTR) continue;
        return -1;
    }
    return (ssize_t)added;
}

static char *find_header_end(char *data, size_t len)
{
    if (len < 4) return NULL;
    for (size_t i = 0; i + 3 < len; i++) {
        if (data[i] == '\r' && data[i + 1] == '\n' &&
            data[i + 2] == '\r' && data[i + 3] == '\n')
            return data + i;
    }
    return NULL;
}

static void conn_consume(conn_buf *b, size_t n)
{
    if (n >= b->len) {
        b->len = 0;
        return;
    }
    memmove(b->data, b->data + n, b->len - n);
    b->len -= n;
}

static int writev_all(int fd, struct iovec *iov, int iovcnt)
{
    int idx = 0;
    while (idx < iovcnt) {
        ssize_t n = writev(fd, iov + idx, iovcnt - idx);
        if (n > 0) {
            size_t left = (size_t)n;
            while (idx < iovcnt && left >= iov[idx].iov_len) {
                left -= iov[idx].iov_len;
                idx++;
            }
            if (idx < iovcnt && left > 0) {
                iov[idx].iov_base = (char *)iov[idx].iov_base + left;
                iov[idx].iov_len -= left;
            }
            continue;
        }
        if (n < 0 && errno == EINTR) continue;
        return -1;
    }
    return 0;
}

static const char *thread_date(void)
{
    static __thread time_t cached_at;
    static __thread char cached[40];
    time_t now = time(NULL);
    if (now != cached_at) {
        lc_rfc1123(cached, sizeof(cached), now);
        cached_at = now;
    }
    return cached;
}

/* ---- request parsing ------------------------------------------------- */

typedef struct {
    size_t header_end;
    size_t body_len;
    bool   close;
    bool   keepalive;
    int    minor;
} parsed_meta;

static void trim_value(char *s)
{
    size_t n = strlen(s);
    while (n && (s[n - 1] == ' ' || s[n - 1] == '\t')) s[--n] = '\0';
}

static int parse_request(lc_request *req, char *block, size_t block_len,
                         parsed_meta *meta)
{
    char *cursor = block;
    char *line_end = strstr(cursor, "\r\n");
    if (!line_end) return 400;
    *line_end = '\0';

    char *method = cursor;
    char *sp1 = strchr(method, ' ');
    if (!sp1) return 400;
    *sp1 = '\0';
    char *target = sp1 + 1;
    char *sp2 = strchr(target, ' ');
    if (!sp2) return 400;
    *sp2 = '\0';
    char *version = sp2 + 1;

    if (strncmp(version, "HTTP/1.", 7) != 0) return 505;
    meta->minor = version[7] == '1' ? 1 : 0;
    meta->keepalive = meta->minor == 1;
    meta->close = false;

    req->method = lc_arena_strdup(req->arena, method);
    char *path = target;
    char *query = strchr(path, '?');
    if (query) {
        *query = '\0';
        req->query = lc_arena_strdup(req->arena, query + 1);
    } else {
        req->query = (char *)"";
    }
    char *decoded = lc_arena_strdup(req->arena, path);
    lc_url_decode(decoded);
    req->path = decoded;

    cursor = line_end + 2;
    size_t header_cap = 16;
    req->headers = lc_arena_alloc(req->arena, header_cap * sizeof(lc_header));
    req->header_count = 0;

    while (cursor < block + block_len) {
        char *end = strstr(cursor, "\r\n");
        if (!end) break;
        if (end == cursor) break; /* end of headers */
        *end = '\0';

        char *colon = strchr(cursor, ':');
        if (!colon) return 400;
        *colon = '\0';
        char *name = cursor;
        char *value = colon + 1;
        while (*value == ' ' || *value == '\t') value++;
        trim_value(value);

        if (req->header_count == header_cap) {
            size_t ncap = header_cap * 2;
            lc_header *next = lc_arena_alloc(req->arena, ncap * sizeof(lc_header));
            memcpy(next, req->headers, req->header_count * sizeof(lc_header));
            req->headers = next;
            header_cap = ncap;
        }
        req->headers[req->header_count].name = lc_arena_strdup(req->arena, name);
        req->headers[req->header_count].value = lc_arena_strdup(req->arena, value);
        req->header_count++;

        cursor = end + 2;
    }

    for (size_t i = 0; i < req->header_count; i++) {
        if (lc_header_eq(req->headers[i].name, "Connection")) {
            if (strstr(req->headers[i].value, "close") ||
                strstr(req->headers[i].value, "Close"))
                meta->close = true;
            if (strstr(req->headers[i].value, "keep-alive") ||
                strstr(req->headers[i].value, "Keep-Alive"))
                meta->keepalive = true;
        }
        if (lc_header_eq(req->headers[i].name, "Content-Length")) {
            char *endptr = NULL;
            long long n = strtoll(req->headers[i].value, &endptr, 10);
            if (n < 0) return 400;
            meta->body_len = (size_t)n;
        }
        if (lc_header_eq(req->headers[i].name, "Transfer-Encoding")) {
            if (strstr(req->headers[i].value, "chunked")) return 501;
        }
    }
    return 0;
}

/* ---- response writing ------------------------------------------------ */

static void response_write(int fd, lc_request *req, lc_response *res,
                           bool keepalive)
{
    bool head = lc_request_is_method(req, "HEAD");
    bool no_body = res->status == 204 || res->status == 304;
    size_t body_len = no_body ? 0 : res->body.len;

    lc_sb head_sb;
    lc_sb_init(&head_sb, res->arena);
    lc_sb_printf(&head_sb, "HTTP/1.1 %d %s\r\n", res->status,
                 lc_status_text(res->status));
    lc_sb_printf(&head_sb, "Date: %s\r\n", thread_date());
    lc_sb_puts(&head_sb, "Server: Laravel-C/" LC_VERSION "\r\n");
    lc_sb_puts(&head_sb, keepalive ? "Connection: keep-alive\r\n"
                                   : "Connection: close\r\n");

    bool has_length = false;
    for (size_t i = 0; i < res->header_count; i++) {
        if (lc_header_eq(res->headers[i].name, "Content-Length")) has_length = true;
        if (lc_header_eq(res->headers[i].name, "Connection")) continue;
        lc_sb_printf(&head_sb, "%s: %s\r\n", res->headers[i].name,
                     res->headers[i].value);
    }
    if (!has_length)
        lc_sb_printf(&head_sb, "Content-Length: %zu\r\n", body_len);
    lc_sb_puts(&head_sb, "\r\n");

    struct iovec iov[2];
    iov[0].iov_base = head_sb.data;
    iov[0].iov_len = head_sb.len;
    iov[1].iov_base = res->body.data;
    iov[1].iov_len = (head || no_body) ? 0 : res->body.len;

    res->sent = writev_all(fd, iov, 2) == 0;
}

static void send_simple(int fd, int status, const char *message)
{
    char body[256];
    int n = snprintf(body, sizeof(body),
                     "{\"message\":\"%s\",\"status\":%d}", message, status);
    char head[512];
    int h = snprintf(head, sizeof(head),
                     "HTTP/1.1 %d %s\r\n"
                     "Content-Type: application/json\r\n"
                     "Content-Length: %d\r\n"
                     "Connection: close\r\n\r\n",
                     status, lc_status_text(status), n);
    struct iovec iov[2] = {
        { head, (size_t)h },
        { body, (size_t)n }
    };
    writev_all(fd, iov, 2);
}

/* ---- connection loop ------------------------------------------------- */

static void handle_connection(server_ctx *ctx, int fd)
{
    struct timeval tv;
    tv.tv_sec = (time_t)ctx->cfg.keepalive_timeout;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));

    char peer_addr[80] = "unknown";
    struct sockaddr_in peer;
    socklen_t peerlen = sizeof(peer);
    if (getpeername(fd, (struct sockaddr *)&peer, &peerlen) == 0) {
        char ip[INET_ADDRSTRLEN];
        if (inet_ntop(AF_INET, &peer.sin_addr, ip, sizeof(ip)))
            snprintf(peer_addr, sizeof(peer_addr), "%s:%u", ip,
                     ntohs(peer.sin_port));
    }

    lc_arena *arena = lc_arena_new(16 * 1024);
    conn_buf in = { 0 };
    size_t max_body = ctx->cfg.max_body ? ctx->cfg.max_body : LC_DEFAULT_MAX_BODY;

    for (;;) {
        size_t header_end = 0;
        for (;;) {
            char *end = find_header_end(in.data, in.len);
            if (end) {
                header_end = (size_t)(end - in.data) + 4;
                break;
            }
            if (in.len > LC_MAX_HEADER) {
                send_simple(fd, 431, "Request header fields too large");
                goto out;
            }
            ssize_t n = conn_fill(&in, fd, in.len + 1);
            if (n <= 0) goto out;
        }

        char *block = lc_arena_alloc(arena, header_end + 1);
        memcpy(block, in.data, header_end);
        block[header_end] = '\0';

        lc_request req;
        lc_request_init(&req, arena);
        parsed_meta meta = { 0 };

        int parse_rc = parse_request(&req, block, header_end, &meta);
        if (parse_rc != 0) {
            if (parse_rc == 501)
                send_simple(fd, 501, "Transfer encoding is not supported");
            else if (parse_rc == 505)
                send_simple(fd, 505, "HTTP version is not supported");
            else
                send_simple(fd, 400, "Malformed request");
            goto out;
        }
        if (meta.body_len > max_body) {
            send_simple(fd, 413, "Request body is too large");
            goto out;
        }

        size_t total = header_end + meta.body_len;
        if (in.len < total) {
            ssize_t n = conn_fill(&in, fd, total);
            if (n <= 0) goto out;
        }

        if (meta.body_len) {
            req.body = lc_arena_alloc(arena, meta.body_len + 1);
            memcpy(req.body, in.data + header_end, meta.body_len);
            req.body[meta.body_len] = '\0';
            req.body_len = meta.body_len;
        }
        conn_consume(&in, total);

        req.remote_addr = lc_arena_strdup(arena, peer_addr);

        lc_response res;
        lc_response_init(&res, arena, 200);
        lc_app_handle(ctx->app, &req, &res);

        bool keepalive = meta.keepalive && !meta.close;
        for (size_t i = 0; i < res.header_count; i++) {
            if (lc_header_eq(res.headers[i].name, "Connection") &&
                lc_strcaseeq(res.headers[i].value, "close")) {
                keepalive = false;
            }
        }
        if (!g_running) keepalive = false;

        response_write(fd, &req, &res, keepalive);

        lc_arena_reset(arena);
        if (!keepalive) break;
    }

out:
    free(in.data);
    lc_arena_free(arena);
    close(fd);
}

/* ---- server ---------------------------------------------------------- */

static void *connection_main(void *arg)
{
    conn_arg *ca = arg;
    handle_connection(ca->ctx, ca->fd);
    __atomic_sub_fetch(&g_active, 1, __ATOMIC_RELAXED);
    free(ca);
    return NULL;
}

int lc_server_run(lc_app *app, lc_server_config config)
{
    if (config.max_connections < 1) config.max_connections = 1024;
    if (config.port <= 0) config.port = 8080;
    if (config.keepalive_timeout <= 0) config.keepalive_timeout = 15;
    if (config.max_body == 0) config.max_body = LC_DEFAULT_MAX_BODY;

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        perror("socket");
        return 1;
    }

    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)config.port);
    addr.sin_addr.s_addr = INADDR_ANY;
    if (config.host && *config.host && strcmp(config.host, "0.0.0.0") != 0) {
        if (inet_pton(AF_INET, config.host, &addr.sin_addr) != 1) {
            fprintf(stderr, "invalid host: %s\n", config.host);
            close(fd);
            return 1;
        }
    }

    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("bind");
        close(fd);
        return 1;
    }
    if (listen(fd, 4096) < 0) {
        perror("listen");
        close(fd);
        return 1;
    }

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);

    static server_ctx ctx;
    ctx.app = app;
    ctx.cfg = config;
    ctx.listen_fd = fd;
    g_running = 1;

    printf("%s %s - listening on http://%s:%d (max %d connections)\n",
           LC_FRAMEWORK_NAME, LC_VERSION,
           (config.host && *config.host) ? config.host : "0.0.0.0",
           config.port, config.max_connections);
    fflush(stdout);

    while (g_running) {
        struct sockaddr_in peer;
        socklen_t peerlen = sizeof(peer);
        int client = accept4(fd, (struct sockaddr *)&peer, &peerlen,
                             SOCK_CLOEXEC);
        if (client < 0) {
            if (errno == EINTR || errno == ECONNABORTED) continue;
            if (!g_running) break;
            continue;
        }

        long active = __atomic_add_fetch(&g_active, 1, __ATOMIC_RELAXED);
        if (active > config.max_connections) {
            __atomic_sub_fetch(&g_active, 1, __ATOMIC_RELAXED);
            send_simple(client, 503, "Server is at capacity");
            close(client);
            continue;
        }

        conn_arg *ca = lc_xmalloc(sizeof(*ca));
        ca->ctx = &ctx;
        ca->fd = client;

        pthread_t tid;
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
        if (pthread_create(&tid, &attr, connection_main, ca) != 0) {
            __atomic_sub_fetch(&g_active, 1, __ATOMIC_RELAXED);
            free(ca);
            close(client);
        }
        pthread_attr_destroy(&attr);
    }

    close(fd);

    /* Give in-flight requests a moment to finish. */
    for (int i = 0; i < 500 && __atomic_load_n(&g_active, __ATOMIC_RELAXED) > 0; i++)
        usleep(10000);

    return 0;
}
