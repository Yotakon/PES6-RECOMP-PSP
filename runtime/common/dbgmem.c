/* PES6_DEBUG_SERVER=1: a small HTTP server on the LAN to read and poke the guest's memory while the
 * game runs (what PPSSPP's remote debugger gives, without adb). The memory is the same the game sees:
 * 0x08800000.. (user RAM), 0x09.. VRAM, the scratchpad, the EBOOT's data, the overlays.
 *
 *   GET /mem?addr=0x08A2BDD0&len=64      hex dump, 16 bytes a line
 *   GET /ram.bin?addr=0x08800000&len=N   the bytes, raw (a script saves them)
 *   POST /poke?addr=0x08A2BDD0           body = hex bytes, written into the guest
 *   GET /                                this help
 *
 * Off unless the variable is set; the port is PES6_DEBUG_PORT (8080 by default). Single connection at
 * a time, so a slow reader does not hold the game: it never takes more than a few milliseconds. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/time.h>

#include "psprecomp/mem.h"
#include "dbgmem.h"

static int g_ls = -1;
static int g_port;
static volatile int g_stop;

static const char *HELP =
    "PES6 memory service\n"
    "GET /mem?addr=0x08A2BDD0&len=64\n"
    "GET /ram.bin?addr=0x08800000&len=1048576\n"
    "POST /poke?addr=0x08A2BDD0  (body: hex bytes)\n";

static int hexval(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static unsigned long query(const char *q, const char *k) {
    const char *p = strstr(q, k);
    if (!p) return 0;
    p += strlen(k);
    return strtoul(p, NULL, 0);
}

static void send_all(int fd, const void *p, size_t n) {
    const char *c = (const char *)p;
    while (n) {
        const ssize_t w = send(fd, c, n, 0);
        if (w <= 0) return;
        c += w; n -= (size_t)w;
    }
}

static void reply(int fd, const char *status, const char *type, const void *body, size_t n) {
    char head[220];
    snprintf(head, sizeof head, "HTTP/1.0 %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\n"
             "Access-Control-Allow-Origin: *\r\nConnection: close\r\n\r\n", status, type, n);
    send_all(fd, head, strlen(head));
    if (n) send_all(fd, body, n);
}

/* addr/len clamped to the masked guest space; a read of a hole returns zeros (PSP_MEM_FAST). */
static int serve(int fd, const char *req) {
    const char *sp = strchr(req, ' ');
    if (!sp) return -1;
    const int is_post = !strncmp(req, "POST", 4);
    const char *path = sp + 1;
    const char *q = strchr(path, '?');
    const size_t plen = q ? (size_t)(q - path) : strlen(path);
    const char *query_str = q ? q + 1 : "";

    if (plen == 1 && path[0] == '/') { reply(fd, "200 OK", "text/plain", HELP, strlen(HELP)); return 0; }

    if (plen == 5 && !strncmp(path, "/poke", 5) && is_post) {
        const unsigned long addr = query(query_str, "addr=");
        const char *body = strstr(req, "\r\n\r\n");
        body = body ? body + 4 : "";
        uint8_t buf[4096];
        size_t n = 0;
        for (const char *p = body; p[0] && p[1] && n < sizeof buf; p += 2) {
            const int hi = hexval(p[0]), lo = hexval(p[1]);
            if (hi < 0 || lo < 0) break;
            buf[n++] = (uint8_t)((hi << 4) | lo);
        }
        const int rc = n ? psp_mem_write_block((uint32_t)addr, buf, (uint32_t)n) : -1;
        char out[64];
        const int k = snprintf(out, sizeof out, "%s %zu bytes at 0x%08lX\n", rc ? "failed" : "wrote", n, addr);
        reply(fd, rc ? "400 Bad Request" : "200 OK", "text/plain", out, (size_t)k);
        return 0;
    }
    const int is_hex = plen == 4 && !strncmp(path, "/mem", 4);
    const int is_raw = plen == 8 && !strncmp(path, "/ram.bin", 8);
    if (is_hex || is_raw) {
        const unsigned long addr = query(query_str, "addr=");
        unsigned long len = query(query_str, "len=");
        if (!len) len = 64;
        const int raw = is_raw;
        const unsigned long cap = raw ? (64u << 20) : (128u << 10);   /* hex is for reading by eye */
        if (len > cap) len = cap;
        static uint8_t buf[(256u << 10)];
        if (raw) {
            char head[200];
            snprintf(head, sizeof head, "HTTP/1.0 200 OK\r\nContent-Type: application/octet-stream\r\n"
                     "Content-Length: %lu\r\nConnection: close\r\n\r\n", len);
            send_all(fd, head, strlen(head));
        }
        for (unsigned long off = 0; off < len; ) {
            const unsigned long n = len - off < sizeof buf ? len - off : sizeof buf;
            if (psp_mem_read_block(buf, (uint32_t)(addr + off), (uint32_t)n) != 0) {
                if (raw) break;
                const char *e = "address not readable\n";
                reply(fd, "404 Not Found", "text/plain", e, strlen(e));
                return 0;
            }
            if (raw) { send_all(fd, buf, n); off += n; continue; }
            char txt[256 * 4];
            size_t o = 0;
            for (unsigned long i = 0; i < n; i += 16) {
                o += (size_t)snprintf(txt + o, sizeof txt - o, "%08lX:", addr + off + i);
                for (unsigned long j = i; j < i + 16; j++)
                    o += (size_t)snprintf(txt + o, sizeof txt - o, j < n ? " %02X" : "   ", buf[j]);
                o += (size_t)snprintf(txt + o, sizeof txt - o, "  ");
                for (unsigned long j = i; j < i + 16 && j < n; j++)
                    txt[o++] = (buf[j] >= 32 && buf[j] < 127) ? (char)buf[j] : '.';
                txt[o++] = '\n';
            }
            reply(fd, "200 OK", "text/plain", txt, o);
            return 0;
        }
        if (raw) return 0;
    }
    const char *nf = "no such resource\n";
    reply(fd, "404 Not Found", "text/plain", nf, strlen(nf));
    return 0;
}

static void *server(void *arg) {
    (void)arg;
    while (!g_stop) {
        struct sockaddr_in peer;
        socklen_t pl = sizeof peer;
        const int fd = accept(g_ls, (struct sockaddr *)&peer, &pl);
        if (fd < 0) { if (g_stop) break; usleep(20000); continue; }
        static char req[70000];
        size_t n = 0;
        struct timeval tv = { 2, 0 };
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        while (n < sizeof req - 1) {
            const ssize_t r = recv(fd, req + n, sizeof req - 1 - n, 0);
            if (r <= 0) break;
            n += (size_t)r;
            req[n] = 0;
            if (strstr(req, "\r\n\r\n") && (!strncmp(req, "GET", 3) || n > 1)) break;
        }
        req[n] = 0;
        serve(fd, req);
        close(fd);
    }
    return NULL;
}

int pes6_dbgmem_start(int port) {
    if (g_ls >= 0) return 0;
    g_port = port > 0 ? port : 8080;
    g_ls = socket(AF_INET, SOCK_STREAM, 0);
    if (g_ls < 0) return -1;
    const int one = 1;
    setsockopt(g_ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    a.sin_port = htons((uint16_t)g_port);
    if (bind(g_ls, (struct sockaddr *)&a, sizeof a) != 0 || listen(g_ls, 4) != 0) {
        close(g_ls); g_ls = -1;
        return -1;
    }
    pthread_t t;
    if (pthread_create(&t, NULL, server, NULL) != 0) { close(g_ls); g_ls = -1; return -1; }
    pthread_detach(t);
    fprintf(stderr, "dbgmem: memory service on port %d (PES6_DEBUG_SERVER)\n", g_port);
    return 0;
}

void pes6_dbgmem_stop(void) {
    g_stop = 1;
    if (g_ls >= 0) { close(g_ls); g_ls = -1; }
}
