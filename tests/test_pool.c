#define _POSIX_C_SOURCE 200809L
#include "pool.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

static size_t checks;
#define CHECK(expr) do { ++checks; if (!(expr)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expr); exit(1); \
} } while (0)

typedef struct {
    pthread_mutex_t mutex;
    pthread_cond_t changed;
    size_t entered, active, max_active, completed;
    int released, error;
    int descriptors[8], hits[8], order[8];
} Gate;

static void gated_handler(Client client, void *context)
{
    Gate *gate = context;
    (void)pthread_mutex_lock(&gate->mutex);
    int index = -1;
    for (size_t i = 0; i < 8; ++i) if (gate->descriptors[i] == client.fd) index = (int)i;
    if (index < 0 || gate->entered >= 8) gate->error = 1;
    else { ++gate->hits[index]; gate->order[gate->entered] = index; }
    ++gate->entered; ++gate->active;
    if (gate->active > gate->max_active) gate->max_active = gate->active;
    (void)pthread_cond_broadcast(&gate->changed);
    while (!gate->released) (void)pthread_cond_wait(&gate->changed, &gate->mutex);
    --gate->active; ++gate->completed;
    (void)pthread_mutex_unlock(&gate->mutex);
    /* Pool, rather than callback, owns and closes the submitted descriptor. */
}

static void wait_entered(Gate *gate, size_t count)
{
    struct timespec deadline;
    CHECK(clock_gettime(CLOCK_REALTIME, &deadline) == 0);
    deadline.tv_sec += 5;
    CHECK(pthread_mutex_lock(&gate->mutex) == 0);
    while (gate->entered < count) {
        int result = pthread_cond_timedwait(&gate->changed, &gate->mutex, &deadline);
        CHECK(result == 0);
    }
    CHECK(pthread_mutex_unlock(&gate->mutex) == 0);
}

static void run_gate_case(size_t workers, size_t queued)
{
    Gate gate;
    Pool pool;
    int sockets[8][2];
    memset(&gate, 0, sizeof(gate));
    for (size_t i = 0; i < 8; ++i) gate.descriptors[i] = -1;
    CHECK(pthread_mutex_init(&gate.mutex, NULL) == 0);
    CHECK(pthread_cond_init(&gate.changed, NULL) == 0);
    size_t accepted = workers + queued;
    for (size_t i = 0; i <= accepted; ++i) {
        CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, sockets[i]) == 0);
        gate.descriptors[i] = sockets[i][0];
    }
    CHECK(pool_start(&pool, workers, queued, gated_handler, &gate) == POOL_OK);
    for (size_t i = 0; i < workers; ++i) {
        Client client = {sockets[i][0], 0};
        CHECK(pool_submit(&pool, client) == POOL_OK);
        /* Synchronize each admission; a one-slot queue cannot race startup. */
        wait_entered(&gate, i + 1);
    }
    for (size_t i = workers; i < accepted; ++i) {
        Client client = {sockets[i][0], 0};
        CHECK(pool_submit(&pool, client) == POOL_OK);
    }
    Client rejected = {sockets[accepted][0], 0};
    CHECK(pool_submit(&pool, rejected) == POOL_FULL);
    CHECK(fcntl(rejected.fd, F_GETFD) >= 0);
    CHECK(pthread_mutex_lock(&gate.mutex) == 0);
    CHECK(gate.entered == workers);
    CHECK(gate.max_active == workers);
    gate.released = 1;
    CHECK(pthread_cond_broadcast(&gate.changed) == 0);
    CHECK(pthread_mutex_unlock(&gate.mutex) == 0);
    CHECK(pool_finish(&pool) == 0);
    CHECK(gate.error == 0 && gate.active == 0);
    CHECK(gate.completed == accepted && gate.entered == accepted);
    CHECK(gate.max_active == workers);
    for (size_t i = 0; i < accepted; ++i) {
        CHECK(gate.hits[i] == 1);
        CHECK(fcntl(sockets[i][0], F_GETFD) == -1 && errno == EBADF);
        CHECK(close(sockets[i][1]) == 0);
        if (workers == 1) CHECK(gate.order[i] == (int)i);
    }
    CHECK(gate.hits[accepted] == 0);
    CHECK(close(sockets[accepted][0]) == 0);
    CHECK(close(sockets[accepted][1]) == 0);
    CHECK(pthread_cond_destroy(&gate.changed) == 0);
    CHECK(pthread_mutex_destroy(&gate.mutex) == 0);
}

int main(void)
{
    Pool pool;
    Gate unused;
    memset(&unused, 0, sizeof(unused));
    CHECK(pool_start(&pool, 0, 1, gated_handler, &unused) != POOL_OK);
    CHECK(pool_start(&pool, POOL_MAX_WORKERS + 1, 1, gated_handler, &unused) != POOL_OK);
    CHECK(pool_start(&pool, 1, 0, gated_handler, &unused) != POOL_OK);
    CHECK(pool_start(&pool, 1, POOL_MAX_QUEUE + 1, gated_handler, &unused) != POOL_OK);
    CHECK(pool_start(&pool, 1, 1, NULL, &unused) != POOL_OK);
    run_gate_case(2, 2);
    run_gate_case(1, 3);
    for (size_t repeat = 0; repeat < 20; ++repeat) run_gate_case(2, 2);
    CHECK(pool_start(&pool, 2, 2, gated_handler, &unused) == POOL_OK);
    CHECK(pool_finish(&pool) == 0);
    printf("pool cases: 4 (bounds, gated concurrency/saturation/drain, FIFO, empty shutdown); stress repetitions: 20; assertions: %zu passed\n", checks);
    return 0;
}
