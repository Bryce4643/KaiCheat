// SPDX-License-Identifier: GPL-2.0-only
// HTTPS GET through the system's ssl service, so the app needs no TLS
// library of its own.
#include "app.h"
#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <netdb.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <unistd.h>

#define MAX_BODY (24 * 1024 * 1024)

bool g_netInsecure;
bool g_netHandshakeFailed;

static bool g_socket_ready, g_ssl_ready, g_context_ready;
static SslContext g_context;

bool netInit(char* error, size_t error_size) {
    if (g_context_ready)
        return true;
    Result rc;
    if (!g_socket_ready) {
        rc = socketInitializeDefault();
        if (R_FAILED(rc)) {
            snprintf(error, error_size, "Network unavailable (socket 0x%x).", rc);
            return false;
        }
        g_socket_ready = true;
    }
    if (!g_ssl_ready) {
        rc = sslInitialize(2);
        if (R_FAILED(rc)) {
            snprintf(error, error_size, "TLS unavailable (ssl 0x%x).", rc);
            return false;
        }
        g_ssl_ready = true;
    }
    rc = sslCreateContext(&g_context, SslVersion_Auto);
    if (R_FAILED(rc)) {
        snprintf(error, error_size, "TLS unavailable (context 0x%x).", rc);
        return false;
    }
    g_context_ready = true;
    return true;
}

void netExit(void) {
    if (g_context_ready)
        sslContextClose(&g_context);
    if (g_ssl_ready)
        sslExit();
    if (g_socket_ready)
        socketExit();
    g_context_ready = g_ssl_ready = g_socket_ready = false;
}

static bool splitUrl(const char* url, char* host, size_t host_size, char* path, size_t path_size) {
    if (strncasecmp(url, "https://", 8) != 0)
        return false;
    const char* h = url + 8;
    const char* slash = strchr(h, '/');
    const size_t n = slash ? (size_t)(slash - h) : strlen(h);
    if (!n || n >= host_size)
        return false;
    memcpy(host, h, n);
    host[n] = '\0';
    snprintf(path, path_size, "%s", slash ? slash : "/");
    return true;
}

static int connectTo(const char* host, char* error, size_t error_size) {
    struct addrinfo hints, *result = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    const int err = getaddrinfo(host, "443", &hints, &result);
    if (err != 0 || !result) {
        snprintf(error, error_size, "Cannot find %s. Is the console online? (DNS %d)", host, err);
        return -1;
    }
    int fd = -1;
    for (struct addrinfo* a = result; a; a = a->ai_next) {
        fd = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (fd < 0)
            continue;
        if (connect(fd, a->ai_addr, a->ai_addrlen) == 0)
            break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(result);
    if (fd < 0)
        snprintf(error, error_size, "Cannot connect to %s.", host);
    return fd;
}

typedef struct {
    char* data;
    size_t size;
    size_t capacity;
} Buffer;

static bool append(Buffer* b, const void* data, size_t size) {
    if (b->size + size + 1 > b->capacity) {
        size_t cap = b->capacity ? b->capacity : 64 * 1024;
        while (cap < b->size + size + 1)
            cap *= 2;
        if (cap > MAX_BODY + 64 * 1024)
            return false;
        char* p = realloc(b->data, cap);
        if (!p)
            return false;
        b->data = p;
        b->capacity = cap;
    }
    memcpy(b->data + b->size, data, size);
    b->size += size;
    b->data[b->size] = '\0';
    return true;
}

/// Finds a header's value in the header block (case-insensitive name).
static bool header(const char* head, const char* name, char* out, size_t size) {
    const size_t n = strlen(name);
    for (const char* line = strstr(head, "\r\n"); line; line = strstr(line, "\r\n")) {
        line += 2;
        if (!strncasecmp(line, name, n) && line[n] == ':') {
            const char* v = line + n + 1;
            while (*v == ' ')
                v++;
            const char* e = strstr(v, "\r\n");
            const size_t len = e ? (size_t)(e - v) : strlen(v);
            snprintf(out, size, "%.*s", (int)len, v);
            return true;
        }
    }
    return false;
}

/// Decodes a chunked body in place. Returns the new length.
static size_t dechunk(char* body, size_t size) {
    size_t in = 0, out = 0;
    while (in < size) {
        char* end;
        const unsigned long chunk = strtoul(body + in, &end, 16);
        const char* line_end = strstr(end, "\r\n");
        if (!line_end)
            break;
        in = (size_t)(line_end - body) + 2;
        if (!chunk || in + chunk > size)
            break;
        memmove(body + out, body + in, chunk);
        out += chunk;
        in += chunk + 2;
    }
    body[out] = '\0';
    return out;
}

static bool getOnce(const char* host, const char* path, Buffer* raw, char* error, size_t error_size) {
    g_netHandshakeFailed = false;
    const int fd = connectTo(host, error, error_size);
    if (fd < 0)
        return false;
    SslConnection conn;
    Result rc = sslContextCreateConnection(&g_context, &conn);
    if (R_FAILED(rc)) {
        close(fd);
        snprintf(error, error_size, "TLS connection: 0x%x", rc);
        return false;
    }
    bool ok = false;
    if (socketSslConnectionSetSocketDescriptor(&conn, fd) < 0 && errno != ENOENT) {
        close(fd);
        snprintf(error, error_size, "TLS socket: errno %d", errno);
        goto done;
    }
    rc = sslConnectionSetHostName(&conn, host, strlen(host) + 1);
    if (R_SUCCEEDED(rc) && g_netInsecure) {
        sslConnectionSetOption(&conn, SslOptionType_SkipDefaultVerify, true);
        rc = sslConnectionSetVerifyOption(&conn, 0);
    }
    if (R_SUCCEEDED(rc))
        rc = sslConnectionSetIoMode(&conn, SslIoMode_Blocking);
    if (R_FAILED(rc)) {
        snprintf(error, error_size, "TLS setup: 0x%x", rc);
        goto done;
    }
    rc = sslConnectionDoHandshake(&conn, NULL, NULL, NULL, 0);
    if (R_FAILED(rc)) {
        g_netHandshakeFailed = true;
        snprintf(error, error_size, "Secure connection to %s failed (0x%x).", host, rc);
        goto done;
    }

    char request[1024];
    const int n = snprintf(request, sizeof(request),
                           "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: KaiCheatManager/" KC_VERSION
                           "\r\nAccept: */*\r\nConnection: close\r\n\r\n",
                           path, host);
    u32 written = 0;
    rc = sslConnectionWrite(&conn, request, (u32)n, &written);
    if (R_FAILED(rc) || written != (u32)n) {
        snprintf(error, error_size, "Sending the request failed (0x%x).", rc);
        goto done;
    }
    static char chunk[0x4000];
    for (;;) {
        u32 got = 0;
        rc = sslConnectionRead(&conn, chunk, sizeof(chunk), &got);
        if (R_FAILED(rc) || got == 0)
            break; // Closed (with Connection: close, an error here is the end).
        if (!append(raw, chunk, got)) {
            snprintf(error, error_size, "The download is too large.");
            goto done;
        }
    }
    ok = raw->size > 0;
    if (!ok)
        snprintf(error, error_size, "No reply from %s (0x%x).", host, rc);
done:
    sslConnectionClose(&conn);
    return ok;
}

bool httpsGet(const char* url, HttpResponse* out, char* error, size_t error_size) {
    memset(out, 0, sizeof(*out));
    char current[1024];
    snprintf(current, sizeof(current), "%s", url);
    for (int redirects = 0; redirects < 5; redirects++) {
        char host[256], path[768];
        if (!splitUrl(current, host, sizeof(host), path, sizeof(path))) {
            snprintf(error, error_size, "Bad URL: %s", current);
            return false;
        }
        Buffer raw = {0};
        if (!getOnce(host, path, &raw, error, error_size)) {
            free(raw.data);
            appLog("GET %s: %s", current, error);
            return false;
        }
        char* body = strstr(raw.data, "\r\n\r\n");
        if (strncmp(raw.data, "HTTP/1.", 7) != 0 || !body) {
            free(raw.data);
            snprintf(error, error_size, "Bad reply from %s.", host);
            return false;
        }
        *body = '\0';
        body += 4;
        const int status = atoi(raw.data + 9);
        appLog("GET %s: %d", current, status);
        char value[1024];
        if (status >= 300 && status < 400 && header(raw.data, "Location", value, sizeof(value))) {
            if (value[0] == '/')
                snprintf(current, sizeof(current), "https://%s%s", host, value);
            else
                snprintf(current, sizeof(current), "%s", value);
            free(raw.data);
            continue;
        }
        size_t size = raw.size - (size_t)(body - raw.data);
        if (header(raw.data, "Transfer-Encoding", value, sizeof(value)) && !strncasecmp(value, "chunked", 7))
            size = dechunk(body, size);
        memmove(raw.data, body, size);
        raw.data[size] = '\0';
        out->body = raw.data;
        out->size = size;
        out->status = status;
        return true;
    }
    snprintf(error, error_size, "Too many redirects.");
    return false;
}
