#include "server.h"
#include "pool.h"

#include <stdio.h>
#include <string.h>

static void usage(FILE *output)
{
    fputs("usage: http-server --port 0..65535 [--workers 1..8] [--queue 1..32] [--timeout-ms 100..10000]\n"
          "Binds only 127.0.0.1. Port 0 requests an ephemeral port. SIGINT/SIGTERM drains the pool.\n",
          output);
}

static int number(const char *text, unsigned maximum, unsigned *value)
{
    unsigned result = 0;
    if (*text == '\0') return 0;
    for (; *text != '\0'; ++text) {
        if (*text < '0' || *text > '9') return 0;
        unsigned digit = (unsigned)(*text - '0');
        if (digit > maximum || result > (maximum - digit) / 10U) return 0;
        result = result * 10U + digit;
        if (result > maximum) return 0;
    }
    *value = result;
    return 1;
}

int main(int argc, char **argv)
{
    ServerConfig config = {0, 2, 8, 1000};
    unsigned seen = 0;
    if (argc == 2 && strcmp(argv[1], "--help") == 0) { usage(stdout); return 0; }
    for (int i = 1; i < argc; i += 2) {
        unsigned bit, maximum, value;
        if (i + 1 == argc) { usage(stderr); return 2; }
        if (strcmp(argv[i], "--port") == 0) { bit = 1; maximum = 65535; }
        else if (strcmp(argv[i], "--workers") == 0) { bit = 2; maximum = POOL_MAX_WORKERS; }
        else if (strcmp(argv[i], "--queue") == 0) { bit = 4; maximum = POOL_MAX_QUEUE; }
        else if (strcmp(argv[i], "--timeout-ms") == 0) { bit = 8; maximum = 10000; }
        else { usage(stderr); return 2; }
        if ((seen & bit) || !number(argv[i + 1], maximum, &value) ||
            ((bit == 2 || bit == 4) && value == 0) || (bit == 8 && value < 100)) {
            usage(stderr); return 2;
        }
        seen |= bit;
        if (bit == 1) config.port = (uint16_t)value;
        else if (bit == 2) config.workers = value;
        else if (bit == 4) config.queue_capacity = value;
        else config.timeout_ms = value;
    }
    if (!(seen & 1)) { usage(stderr); return 2; }
    return server_run(&config);
}
