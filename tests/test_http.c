#include "http.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static size_t cases, checks;
#define CHECK(expr) do { ++checks; if (!(expr)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expr); exit(1); \
} } while (0)

static int parse(const char *text, HttpRequest *request)
{
    return http_parse((const unsigned char *)text, strlen(text), request);
}

static void valid_requests(void)
{
    HttpRequest request;
    CHECK(parse("GET / HTTP/1.1\r\nHost: synthetic.test\r\n\r\n", &request) == 200);
    CHECK(request.head == 0 && strcmp(request.target, "/") == 0);
    CHECK(parse("HEAD /data HTTP/1.1\r\nhOsT: synthetic.test\r\nContent-Length: 0\r\n\r\n", &request) == 200);
    CHECK(request.head == 1 && strcmp(request.target, "/data") == 0);
}

static void incomplete_prefixes(void)
{
    const char *valid = "GET /health HTTP/1.1\r\nHost: test\r\n\r\n";
    HttpRequest request;
    for (size_t length = 0; length < strlen(valid); ++length)
        CHECK(http_parse((const unsigned char *)valid, length, &request) == 0);
    CHECK(parse(valid, &request) == 200);
}

static void request_line_errors(void)
{
    HttpRequest request;
    const char *bad[] = {
        "GET  / HTTP/1.1\r\nHost: a\r\n\r\n", "GET /\r\nHost: a\r\n\r\n",
        "GET / HTTP/1.1 extra\r\nHost: a\r\n\r\n", "GET relative HTTP/1.1\r\nHost: a\r\n\r\n",
        "GET / HTTP/x\r\nHost: a\r\n\r\n", "GET / HTTP/1.1\nHost: a\r\n\r\n"
    };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) CHECK(parse(bad[i], &request) == 400);
    CHECK(parse("POST / HTTP/1.1\r\nHost: a\r\n\r\n", &request) == 405);
    CHECK(parse("GET / HTTP/1.0\r\nHost: a\r\n\r\n", &request) == 505);
}

static void host_and_header_errors(void)
{
    HttpRequest request;
    const char *bad[] = {
        "GET / HTTP/1.1\r\n\r\n", "GET / HTTP/1.1\r\nHost:\r\n\r\n",
        "GET / HTTP/1.1\r\nHost: a\r\nhost: b\r\n\r\n",
        "GET / HTTP/1.1\r\nHost : a\r\n\r\n", "GET / HTTP/1.1\r\n Host: a\r\n\r\n",
        "GET / HTTP/1.1\r\nHost: a\r\nX@Bad: value\r\n\r\n",
        "GET / HTTP/1.1\r\nHost: a\r\nMissing-Colon\r\n\r\n",
        "GET / HTTP/1.1\r\nHost: a\r\nX: value\x01\r\n\r\n"
    };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) CHECK(parse(bad[i], &request) == 400);
    const unsigned char nul[] = "GET / HTTP/1.1\r\nHost: a\0b\r\n\r\n";
    CHECK(http_parse(nul, sizeof(nul) - 1, &request) == 400);
}

static void body_and_framing_errors(void)
{
    HttpRequest request;
    const char *bad[] = {
        "GET / HTTP/1.1\r\nHost: a\r\nContent-Length: 1\r\n\r\nx",
        "GET / HTTP/1.1\r\nHost: a\r\nContent-Length: 0\r\nContent-Length: 0\r\n\r\n",
        "GET / HTTP/1.1\r\nHost: a\r\nContent-Length: +0\r\n\r\n",
        "GET / HTTP/1.1\r\nHost: a\r\nContent-Length: -0\r\n\r\n",
        "GET / HTTP/1.1\r\nHost: a\r\nContent-Length: 0x0\r\n\r\n",
        "GET / HTTP/1.1\r\nHost: a\r\nTransfer-Encoding: identity\r\n\r\n",
        "GET / HTTP/1.1\r\nHost: a\r\n\r\nunexpected-body",
        "GET / HTTP/1.1\r\nHost: a\r\n\r\nGET / HTTP/1.1\r\nHost: a\r\n\r\n"
    };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) CHECK(parse(bad[i], &request) == 400);
}

static void header_count_boundary(void)
{
    HttpRequest request;
    char buffer[HTTP_MAX_HEADER_BYTES + 1];
    strcpy(buffer, "GET / HTTP/1.1\r\nHost: a\r\n");
    for (size_t i = 1; i < HTTP_MAX_HEADERS; ++i) strcat(buffer, "X: a\r\n");
    strcat(buffer, "\r\n");
    CHECK(parse(buffer, &request) == 200);
    size_t length = strlen(buffer);
    strcpy(buffer + length - 2, "X: a\r\n\r\n");
    CHECK(parse(buffer, &request) == 431);
}

static void byte_and_target_boundaries(void)
{
    HttpRequest request;
    char buffer[HTTP_MAX_HEADER_BYTES + 2];
    const char *prefix = "GET / HTTP/1.1\r\nHost: a\r\nX: ";
    size_t prefix_length = strlen(prefix);
    memcpy(buffer, prefix, prefix_length);
    memset(buffer + prefix_length, 'a', HTTP_MAX_HEADER_BYTES - prefix_length - 4);
    memcpy(buffer + HTTP_MAX_HEADER_BYTES - 4, "\r\n\r\n", 5);
    CHECK(http_parse((const unsigned char *)buffer, HTTP_MAX_HEADER_BYTES, &request) == 200);
    buffer[HTTP_MAX_HEADER_BYTES] = 'x';
    CHECK(http_parse((const unsigned char *)buffer, HTTP_MAX_HEADER_BYTES + 1, &request) == 431);
    strcpy(buffer, "GET /");
    memset(buffer + 5, 'a', HTTP_MAX_TARGET - 1);
    strcpy(buffer + 4 + HTTP_MAX_TARGET, " HTTP/1.1\r\nHost: a\r\n\r\n");
    CHECK(parse(buffer, &request) == 200);
    CHECK(strlen(request.target) == HTTP_MAX_TARGET);
    buffer[4 + HTTP_MAX_TARGET] = 'a';
    strcpy(buffer + 5 + HTTP_MAX_TARGET, " HTTP/1.1\r\nHost: a\r\n\r\n");
    CHECK(parse(buffer, &request) == 400);
}

static void response_contract(void)
{
    HttpRequest request = {0};
    char output[HTTP_RESPONSE_CAP];
    strcpy(request.target, "/health");
    size_t length = http_response(&request, 200, output, sizeof(output));
    CHECK(length > 0 && length < sizeof(output));
    CHECK(strstr(output, "HTTP/1.1 200 ") == output);
    CHECK(strstr(output, "Content-Length: 3\r\n") != NULL);
    CHECK(strstr(output, "Connection: close\r\n") != NULL);
    const char *body = strstr(output, "\r\n\r\n");
    CHECK(body != NULL);
    CHECK(strcmp(body + 4, "ok\n") == 0);
    request.head = 1;
    CHECK(http_response(&request, 200, output, sizeof(output)) > 0);
    CHECK(strstr(output, "Content-Length: 3\r\n") != NULL);
    body = strstr(output, "\r\n\r\n");
    CHECK(body != NULL);
    CHECK(strcmp(body + 4, "") == 0);
    CHECK(http_response(&request, 200, output, 1) == 0);
    request.head = 0;
    strcpy(request.target, "/missing");
    CHECK(http_response(&request, 200, output, sizeof(output)) > 0);
    CHECK(strstr(output, "HTTP/1.1 404 ") == output);
    CHECK(http_response(&request, 405, output, sizeof(output)) > 0);
    CHECK(strstr(output, "Allow: GET, HEAD\r\n") != NULL);
}

static void deterministic_malformed_bytes(void)
{
    unsigned state = 43;
    unsigned char bytes[256];
    HttpRequest request;
    for (size_t trial = 0; trial < 1000; ++trial) {
        size_t length = trial % sizeof(bytes);
        for (size_t i = 0; i < length; ++i) {
            state = state * 1664525U + 1013904223U;
            bytes[i] = (unsigned char)(state >> 24);
        }
        int result = http_parse(bytes, length, &request);
        CHECK(result == 0 || result == 200 || result == 400 || result == 405 || result == 431 || result == 505);
    }
}

static void run(const char *name, void (*test)(void))
{
    test(); ++cases; printf("HTTP case %zu: %s passed\n", cases, name);
}

int main(void)
{
    run("valid requests", valid_requests);
    run("incomplete prefixes", incomplete_prefixes);
    run("request line errors", request_line_errors);
    run("host and header errors", host_and_header_errors);
    run("body and framing errors", body_and_framing_errors);
    run("header count boundary", header_count_boundary);
    run("byte and target boundaries", byte_and_target_boundaries);
    run("response contract", response_contract);
    run("1000 deterministic malformed inputs", deterministic_malformed_bytes);
    printf("HTTP cases: %zu; assertions: %zu passed\n", cases, checks);
    return 0;
}
