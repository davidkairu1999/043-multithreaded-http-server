#ifndef PROJECT100_HTTP_H
#define PROJECT100_HTTP_H

#include <stddef.h>

#define HTTP_MAX_HEADER_BYTES 4096
#define HTTP_MAX_HEADERS 32
#define HTTP_MAX_TARGET 128
#define HTTP_RESPONSE_CAP 2048

typedef struct {
    int head;
    char target[HTTP_MAX_TARGET + 1];
} HttpRequest;

/* Zero means incomplete. Otherwise returns an HTTP status; 200 means valid.
   This educational subset accepts HTTP/1.1 without a request body. */
int http_parse(const unsigned char *data, size_t length, HttpRequest *request);
/* NUL-terminates on success; returned wire length excludes the terminator. */
size_t http_response(const HttpRequest *request, int status, char *out, size_t capacity);

#endif
