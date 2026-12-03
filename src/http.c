#include "http.h"

#include <stdio.h>
#include <string.h>

static int token_byte(unsigned char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || strchr("!#$%&'*+-.^_`|~", (int)c) != NULL;
}

static unsigned char lower(unsigned char c)
{
    return c >= 'A' && c <= 'Z' ? (unsigned char)(c + ('a' - 'A')) : c;
}

static int equal_name(const unsigned char *bytes, size_t length, const char *name)
{
    if (strlen(name) != length) return 0;
    for (size_t i = 0; i < length; ++i)
        if (lower(bytes[i]) != (unsigned char)name[i]) return 0;
    return 1;
}

static int host_valid(const unsigned char *value, size_t length)
{
    size_t i = 0;
    while (i < length && value[i] != ':') {
        unsigned char c = lower(value[i]);
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '.')) return 0;
        ++i;
    }
    if (i == 0) return 0;
    if (i == length) return 1;
    if (++i == length) return 0;
    unsigned port = 0;
    for (; i < length; ++i) {
        if (value[i] < '0' || value[i] > '9') return 0;
        unsigned digit = (unsigned)(value[i] - '0');
        if (port > (65535U - digit) / 10U) return 0;
        port = port * 10U + digit;
    }
    return 1;
}

static int hex_byte(unsigned char c)
{
    c = lower(c);
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
}

static int target_valid(const unsigned char *target, size_t length)
{
    if (length == 0 || target[0] != '/' || length > HTTP_MAX_TARGET) return 0;
    for (size_t i = 0; i < length; ++i) {
        unsigned char c = lower(target[i]);
        if (c == '%') {
            if (length - i < 3 || !hex_byte(target[i + 1]) || !hex_byte(target[i + 2])) return 0;
            i += 2;
        } else if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                     strchr("-._~:/?[]@!$&'()*+,;=", (int)c) != NULL)) return 0;
    }
    return 1;
}

int http_parse(const unsigned char *data, size_t length, HttpRequest *request)
{
    size_t end = 0, line_end = 0;
    int method_ok = 0, version_ok = 0;
    unsigned hosts = 0, lengths = 0, headers = 0;
    if (request == NULL || (data == NULL && length != 0)) return 400;
    memset(request, 0, sizeof(*request));
    if (length > HTTP_MAX_HEADER_BYTES) return 431;
    for (size_t i = 0; i < length; ++i) {
        unsigned char c = data[i];
        if (c == 0 || c >= 127 || (c < 32 && c != '\t' && c != '\r' && c != '\n')) return 400;
        if (c == '\n' && (i == 0 || data[i - 1] != '\r')) return 400;
        if (c == '\r' && i + 1 < length && data[i + 1] != '\n') return 400;
        if (i >= 3 && memcmp(data + i - 3, "\r\n\r\n", 4) == 0) { end = i + 1; break; }
    }
    if (end == 0) return length == HTTP_MAX_HEADER_BYTES ? 431 : 0;
    if (end != length) return 400;
    while (line_end + 1 < end && !(data[line_end] == '\r' && data[line_end + 1] == '\n')) ++line_end;
    const unsigned char *first_space = memchr(data, ' ', line_end);
    if (first_space == NULL || first_space == data) return 400;
    size_t method_length = (size_t)(first_space - data);
    for (size_t i = 0; i < method_length; ++i) if (!token_byte(data[i])) return 400;
    request->head = method_length == 4 && memcmp(data, "HEAD", 4) == 0;
    method_ok = request->head || (method_length == 3 && memcmp(data, "GET", 3) == 0);
    size_t target_start = method_length + 1;
    const unsigned char *second_space = memchr(data + target_start, ' ', line_end - target_start);
    if (second_space == NULL) return 400;
    size_t target_length = (size_t)(second_space - (data + target_start));
    if (!target_valid(data + target_start, target_length)) return 400;
    memcpy(request->target, data + target_start, target_length);
    request->target[target_length] = '\0';
    size_t version_start = (size_t)(second_space - data) + 1;
    if (line_end - version_start != 8 || memcmp(data + version_start, "HTTP/", 5) != 0 ||
        data[version_start + 5] < '0' || data[version_start + 5] > '9' ||
        data[version_start + 6] != '.' || data[version_start + 7] < '0' || data[version_start + 7] > '9')
        return 400;
    version_ok = memcmp(data + version_start, "HTTP/1.1", 8) == 0;
    size_t position = line_end + 2;
    while (position < end - 2) {
        size_t stop = position;
        if (++headers > HTTP_MAX_HEADERS) return 431;
        while (stop + 1 < end && !(data[stop] == '\r' && data[stop + 1] == '\n')) ++stop;
        const unsigned char *colon = memchr(data + position, ':', stop - position);
        if (colon == NULL || colon == data + position) return 400;
        size_t name_length = (size_t)(colon - (data + position));
        for (size_t i = 0; i < name_length; ++i)
            if (!token_byte(data[position + i])) return 400;
        size_t value_start = (size_t)(colon - data) + 1, value_end = stop;
        while (value_start < value_end && (data[value_start] == ' ' || data[value_start] == '\t')) ++value_start;
        while (value_end > value_start && (data[value_end - 1] == ' ' || data[value_end - 1] == '\t')) --value_end;
        if (equal_name(data + position, name_length, "host")) {
            if (++hosts != 1 || !host_valid(data + value_start, value_end - value_start)) return 400;
        } else if (equal_name(data + position, name_length, "content-length")) {
            if (++lengths != 1 || value_start == value_end) return 400;
            /* The only supported body length is zero; no integer conversion. */
            for (size_t i = value_start; i < value_end; ++i) if (data[i] != '0') return 400;
        } else if (equal_name(data + position, name_length, "transfer-encoding") ||
                   equal_name(data + position, name_length, "expect") ||
                   equal_name(data + position, name_length, "upgrade")) return 400;
        position = stop + 2;
    }
    if (hosts != 1) return 400;
    if (!version_ok) return 505;
    return method_ok ? 200 : 405;
}

size_t http_response(const HttpRequest *request, int status, char *out, size_t capacity)
{
    const char *body = "bad request\n", *reason = "Bad Request", *type = "text/plain; charset=utf-8";
    if (request == NULL || out == NULL || capacity == 0) return 0;
    if (status == 200) {
        reason = "OK";
        if (strcmp(request->target, "/") == 0) body = "Project 043 loopback HTTP server\n";
        else if (strcmp(request->target, "/health") == 0) body = "ok\n";
        else if (strcmp(request->target, "/data") == 0) {
            body = "{\"project\":43,\"sample\":[2,3,5]}\n";
            type = "application/json";
        } else status = 404;
    }
    switch (status) {
        case 200: break;
        case 400: break;
        case 404: body = "not found\n"; reason = "Not Found"; break;
        case 405: body = "method not allowed\n"; reason = "Method Not Allowed"; break;
        case 431: body = "headers too large\n"; reason = "Request Header Fields Too Large"; break;
        case 503: body = "server busy\n"; reason = "Service Unavailable"; break;
        case 505: body = "HTTP version not supported\n"; reason = "HTTP Version Not Supported"; break;
        default: return 0;
    }
    size_t body_length = strlen(body);
    int written = snprintf(out, capacity,
        "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\nConnection: close\r\n%s\r\n",
        status, reason, type, body_length, status == 405 ? "Allow: GET, HEAD\r\n" : "");
    if (written < 0 || (size_t)written >= capacity) return 0;
    size_t length = (size_t)written;
    if (!request->head) {
        if (body_length >= capacity - length) return 0;
        memcpy(out + length, body, body_length);
        length += body_length;
        out[length] = '\0';
    }
    return length;
}
