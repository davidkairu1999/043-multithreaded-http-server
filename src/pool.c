#include "pool.h"

#include <errno.h>
#include <string.h>
#include <unistd.h>

static void *work(void *argument)
{
    Pool *pool = argument;
    for (;;) {
        if (pthread_mutex_lock(&pool->mutex) != 0) return NULL;
        while (pool->count == 0 && !pool->stopping) {
            int error = pthread_cond_wait(&pool->available, &pool->mutex);
            if (error != 0) { pool->failure = error; pool->stopping = 1; break; }
        }
        if (pool->failure || (pool->stopping && pool->count == 0)) {
            (void)pthread_mutex_unlock(&pool->mutex);
            return NULL;
        }
        Client client = pool->queue[pool->head];
        pool->head = (pool->head + 1) % pool->capacity;
        --pool->count;
        if (pthread_mutex_unlock(&pool->mutex) != 0) { (void)close(client.fd); return NULL; }
        pool->handler(client, pool->context);
        (void)close(client.fd);
    }
}

int pool_start(Pool *pool, size_t workers, size_t capacity, PoolHandler handler, void *context)
{
    if (pool == NULL || handler == NULL || workers == 0 || workers > POOL_MAX_WORKERS ||
        capacity == 0 || capacity > POOL_MAX_QUEUE) return EINVAL;
    memset(pool, 0, sizeof(*pool));
    pool->capacity = capacity;
    pool->handler = handler;
    pool->context = context;
    int error = pthread_mutex_init(&pool->mutex, NULL);
    if (error != 0) return error;
    error = pthread_cond_init(&pool->available, NULL);
    if (error != 0) { (void)pthread_mutex_destroy(&pool->mutex); return error; }
    pool->initialized = 1;
    for (size_t i = 0; i < workers; ++i) {
        error = pthread_create(&pool->threads[i], NULL, work, pool);
        if (error != 0) { (void)pool_finish(pool); return error; }
        ++pool->workers;
    }
    return 0;
}

int pool_submit(Pool *pool, Client client)
{
    if (pool == NULL || !pool->initialized || client.fd < 0) return POOL_ERROR;
    if (pthread_mutex_lock(&pool->mutex) != 0) return POOL_ERROR;
    int result = POOL_OK;
    if (pool->stopping || pool->failure) result = POOL_STOPPED;
    else if (pool->count == pool->capacity) result = POOL_FULL;
    else {
        size_t tail = (pool->head + pool->count) % pool->capacity;
        pool->queue[tail] = client;
        ++pool->count;
        int error = pthread_cond_signal(&pool->available);
        if (error != 0) {
            --pool->count;
            pool->failure = error;
            result = POOL_ERROR;
        }
    }
    (void)pthread_mutex_unlock(&pool->mutex);
    return result;
}

int pool_finish(Pool *pool)
{
    if (pool == NULL || !pool->initialized) return EINVAL;
    int error = pthread_mutex_lock(&pool->mutex);
    if (error != 0) return error;
    pool->stopping = 1;
    int wake_error = pthread_cond_broadcast(&pool->available);
    (void)pthread_mutex_unlock(&pool->mutex);
    if (wake_error != 0) return wake_error;
    for (size_t i = 0; i < pool->workers; ++i) {
        error = pthread_join(pool->threads[i], NULL);
        if (error != 0) return error;
    }
    /* Internal synchronization failure may leave queued descriptors unserved. */
    while (pool->count != 0) {
        (void)close(pool->queue[pool->head].fd);
        pool->head = (pool->head + 1) % pool->capacity;
        --pool->count;
    }
    error = pool->failure;
    int cond_error = pthread_cond_destroy(&pool->available);
    int mutex_error = pthread_mutex_destroy(&pool->mutex);
    pool->initialized = 0;
    return error != 0 ? error : cond_error != 0 ? cond_error : mutex_error;
}
