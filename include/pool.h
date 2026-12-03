#ifndef PROJECT100_POOL_H
#define PROJECT100_POOL_H

#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

#define POOL_MAX_WORKERS 8
#define POOL_MAX_QUEUE 32

typedef struct { int fd; int64_t deadline_ms; } Client;
typedef void (*PoolHandler)(Client client, void *context);

enum { POOL_OK = 0, POOL_FULL = 1, POOL_STOPPED = 2, POOL_ERROR = 3 };

/* Fields are implementation-owned. The handler executes outside the mutex.
   Successful submission transfers descriptor ownership to the pool. */
typedef struct {
    pthread_mutex_t mutex;
    pthread_cond_t available;
    pthread_t threads[POOL_MAX_WORKERS];
    Client queue[POOL_MAX_QUEUE];
    size_t capacity, head, count, workers;
    int stopping, failure, initialized;
    PoolHandler handler;
    void *context;
} Pool;

int pool_start(Pool *pool, size_t workers, size_t capacity, PoolHandler handler, void *context);
int pool_submit(Pool *pool, Client client);
/* Call only after producers stop. Drains, joins and destroys synchronization.
   No API calls may overlap finish except already-running worker callbacks. */
int pool_finish(Pool *pool);

#endif
