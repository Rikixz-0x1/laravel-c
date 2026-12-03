/*
 * lcbench — small keep-alive HTTP load generator used to compare servers.
 *
 *   ./build/lcbench -u http://127.0.0.1:8080/api/ping -c 32 -n 20000
 *
 * Prints one JSON object: rps, total, errors, latency percentiles (ms).
 */
#include <arpa/inet.h>
#include <errno.h>
#include <math.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

typedef struct {
    char *host;
    int   port;
    char *path;
    int   requests;
    int   warmup;
    int   close_mode;
} config;

typedef struct {
    config *cfg;
    int     id;
    int     completed;
    int     errors;
    double *latencies;
    size_t  lat_count;
} worker;

static atomic_int g_ready = 0;
static atomic_int g_go = 0;

static double now_ms(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (double)tv.tv_sec * 1000.0 + (double)tv.tv_usec / 1000.0;
}

static int connect_to(const char *host, int port)
{
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    char portbuf[16];
    snprintf(portbuf, sizeof(portbuf), "%d", port);
    if (getaddrinfo(host, portbuf, &hints, &res) != 0) return -1;

    int fd = socket(res->ai_family, res->ai_socktype, 0);
    if (fd < 0) {
        freeaddrinfo(res);
        return -1;
    }
    int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    if (connect(fd, res->ai_addr, res->ai_addrlen) < 0) {
        close(fd);
        freeaddrinfo(res);
        return -1;
    }
    freeaddrinfo(res);

    struct timeval tv = { 10, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    return fd;
}

static int send_all(int fd, const char *data, size_t len)
{
    while (len) {
        ssize_t n = send(fd, data, len, MSG_NOSIGNAL);
        if (n > 0) {
            data += n;
            len -= (size_t)n;
            continue;
        }
        if (n < 0 && errno == EINTR) continue;
        return -1;
    }
    return 0;
}

/* Reads one full HTTP response. Returns body bytes, -1 on error. */
static long read_response(int fd, char *buf, size_t cap)
{
    size_t len = 0;
    size_t header_end = 0;
    long content_length = 0;
    int have_length = 0;
    int close_delimited = 0;

    while (len < cap) {
        ssize_t n = recv(fd, buf + len, cap - len, 0);
        if (n <= 0) {
            if (n < 0 && errno == EINTR) continue;
            if (n == 0 && header_end)
                return (long)(len - header_end);
            return -1;
        }
        len += (size_t)n;
        buf[len < cap ? len : cap - 1] = '\0';

        if (!header_end) {
            char *end = strstr(buf, "\r\n\r\n");
            if (end) {
                header_end = (size_t)(end - buf) + 4;
                if (strncmp(buf, "HTTP/1.", 7) != 0) return -1;
                int status = atoi(buf + 9);
                if (status < 200 || status >= 300) return -1;

                char *cl = strstr(buf, "Content-Length:");
                if (!cl) cl = strstr(buf, "content-length:");
                if (cl) {
                    content_length = strtol(cl + 15, NULL, 10);
                    have_length = 1;
                }
                if (!have_length &&
                    (strstr(buf, "Connection: close") ||
                     strstr(buf, "HTTP/1.0"))) {
                    close_delimited = 1;
                }
            }
        }
        if (header_end && have_length) {
            if (len >= header_end + (size_t)content_length) return content_length;
        } else if (header_end && close_delimited) {
            continue; /* wait for EOF (PHP's built-in server style) */
        } else if (header_end) {
            return 0;
        }
    }
    return -1;
}

static void *worker_main(void *arg)
{
    worker *w = arg;
    config *cfg = w->cfg;
    size_t total = (size_t)(cfg->requests + cfg->warmup);
    w->latencies = malloc(total * sizeof(double));
    if (!w->latencies) return NULL;

    char request[1024];
    int req_len = snprintf(request, sizeof(request),
                           "GET %s HTTP/1.1\r\nHost: %s:%d\r\n"
                           "Connection: %s\r\nAccept: application/json\r\n"
                           "User-Agent: lcbench/0.1\r\n\r\n",
                           cfg->path, cfg->host, cfg->port,
                           cfg->close_mode ? "close" : "keep-alive");

    int fd = connect_to(cfg->host, cfg->port);
    if (fd < 0) {
        w->errors = cfg->requests + cfg->warmup;
        atomic_fetch_add(&g_ready, 1);
        return NULL;
    }

    char *buf = malloc(1 << 20);
    if (!buf) {
        close(fd);
        w->errors = cfg->requests + cfg->warmup;
        atomic_fetch_add(&g_ready, 1);
        return NULL;
    }

    atomic_fetch_add(&g_ready, 1);
    while (!atomic_load(&g_go)) { }

    for (int i = 0; i < cfg->warmup; i++) {
        if (send_all(fd, request, (size_t)req_len) < 0 ||
            read_response(fd, buf, 1 << 20) < 0) {
            close(fd);
            fd = connect_to(cfg->host, cfg->port);
            if (fd < 0) {
                w->errors++;
                break;
            }
        } else if (cfg->close_mode) {
            close(fd);
            fd = connect_to(cfg->host, cfg->port);
            if (fd < 0) {
                w->errors++;
                break;
            }
        }
    }

    for (int i = 0; i < cfg->requests; i++) {
        double start = now_ms();
        if (send_all(fd, request, (size_t)req_len) < 0 ||
            read_response(fd, buf, 1 << 20) < 0) {
            w->errors++;
            close(fd);
            fd = connect_to(cfg->host, cfg->port);
            if (fd < 0) break;
            continue;
        }
        double elapsed = now_ms() - start;
        if (w->lat_count < total) w->latencies[w->lat_count++] = elapsed;
        w->completed++;
        if (cfg->close_mode) {
            close(fd);
            fd = connect_to(cfg->host, cfg->port);
            if (fd < 0) {
                w->errors++;
                break;
            }
        }
    }

    close(fd);
    free(buf);
    return NULL;
}

static int cmp_double(const void *a, const void *b)
{
    double da = *(const double *)a;
    double db = *(const double *)b;
    return (da > db) - (da < db);
}

static double percentile(double *values, size_t n, double p)
{
    if (n == 0) return 0;
    double idx = p * (double)(n - 1);
    size_t lo = (size_t)floor(idx);
    size_t hi = (size_t)ceil(idx);
    if (hi >= n) hi = n - 1;
    double frac = idx - (double)lo;
    return values[lo] * (1.0 - frac) + values[hi] * frac;
}

static void usage(const char *argv0)
{
    fprintf(stderr,
            "usage: %s -u URL [-c connections] [-n requests] [-w warmup] [--close]\n",
            argv0);
}

int main(int argc, char **argv)
{
    config cfg = { .host = NULL, .port = 80, .path = NULL,
                   .requests = 10000, .warmup = 100 };
    int connections = 32;

    char *url = NULL;
    for (int i = 1; i < argc; i++) {
        if ((strcmp(argv[i], "-u") == 0 || strcmp(argv[i], "--url") == 0) &&
            i + 1 < argc) {
            url = argv[++i];
        } else if ((strcmp(argv[i], "-c") == 0 || strcmp(argv[i], "--connections") == 0)
                   && i + 1 < argc) {
            connections = atoi(argv[++i]);
        } else if ((strcmp(argv[i], "-n") == 0 || strcmp(argv[i], "--requests") == 0)
                   && i + 1 < argc) {
            cfg.requests = atoi(argv[++i]);
        } else if ((strcmp(argv[i], "-w") == 0 || strcmp(argv[i], "--warmup") == 0)
                   && i + 1 < argc) {
            cfg.warmup = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--close") == 0) {
            cfg.close_mode = 1;
        } else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            usage(argv[0]);
            return 0;
        } else {
            usage(argv[0]);
            return 1;
        }
    }
    if (!url || connections < 1 || cfg.requests < 1) {
        usage(argv[0]);
        return 1;
    }

    char host[256];
    int port = 80;
    char path[1024];
    const char *p = url;
    if (strncmp(p, "http://", 7) == 0) p += 7;
    const char *slash = strchr(p, '/');
    const char *colon = strchr(p, ':');
    size_t host_len;
    if (colon && (!slash || colon < slash)) {
        host_len = (size_t)(colon - p);
        port = atoi(colon + 1);
    } else {
        host_len = slash ? (size_t)(slash - p) : strlen(p);
    }
    if (host_len >= sizeof(host)) host_len = sizeof(host) - 1;
    memcpy(host, p, host_len);
    host[host_len] = '\0';
    snprintf(path, sizeof(path), "%s", slash ? slash : "/");

    cfg.host = host;
    cfg.port = port;
    cfg.path = path;

    pthread_t *threads = calloc((size_t)connections, sizeof(pthread_t));
    worker *workers = calloc((size_t)connections, sizeof(worker));
    for (int i = 0; i < connections; i++) {
        workers[i].cfg = &cfg;
        workers[i].id = i;
        if (pthread_create(&threads[i], NULL, worker_main, &workers[i]) != 0) {
            fprintf(stderr, "failed to create worker %d\n", i);
            return 1;
        }
    }
    while (atomic_load(&g_ready) < connections) usleep(1000);

    double start = now_ms();
    atomic_store(&g_go, 1);

    for (int i = 0; i < connections; i++) pthread_join(threads[i], NULL);
    double elapsed = now_ms() - start;

    int completed = 0, errors = 0;
    size_t lat_total = 0;
    for (int i = 0; i < connections; i++) {
        completed += workers[i].completed;
        errors += workers[i].errors;
        lat_total += workers[i].lat_count;
    }

    double *all = malloc((lat_total ? lat_total : 1) * sizeof(double));
    size_t k = 0;
    for (int i = 0; i < connections; i++) {
        for (size_t j = 0; j < workers[i].lat_count; j++)
            all[k++] = workers[i].latencies[j];
        free(workers[i].latencies);
    }
    qsort(all, lat_total, sizeof(double), cmp_double);

    double rps = elapsed > 0 ? (double)completed / (elapsed / 1000.0) : 0;
    double p50 = percentile(all, lat_total, 0.50);
    double p95 = percentile(all, lat_total, 0.95);
    double p99 = percentile(all, lat_total, 0.99);
    double mean = 0;
    for (size_t i = 0; i < lat_total; i++) mean += all[i];
    if (lat_total) mean /= (double)lat_total;

    printf("{\n");
    printf("  \"url\": \"%s\",\n", url);
    printf("  \"connections\": %d,\n", connections);
    printf("  \"requests\": %d,\n", completed);
    printf("  \"errors\": %d,\n", errors);
    printf("  \"elapsed_ms\": %.2f,\n", elapsed);
    printf("  \"rps\": %.2f,\n", rps);
    printf("  \"latency_ms\": { \"mean\": %.3f, \"p50\": %.3f, \"p95\": %.3f, \"p99\": %.3f }\n",
           mean, p50, p95, p99);
    printf("}\n");

    free(all);
    free(workers);
    free(threads);
    return errors ? 2 : 0;
}
