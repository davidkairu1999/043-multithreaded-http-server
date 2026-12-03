#ifndef PROJECT100_SERVER_H
#define PROJECT100_SERVER_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint16_t port;
    size_t workers;
    size_t queue_capacity;
    unsigned timeout_ms;
} ServerConfig;

int server_run(const ServerConfig *config);

#endif
