#define _POSIX_C_SOURCE 200809L
#include "server.h"
#include "http.h"
#include "io.h"
#include "pool.h"

#include <arpa/inet.h>
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static volatile sig_atomic_t stop_requested;
static volatile sig_atomic_t signal_write_fd = -1;

static void request_stop(int signo)
{
    int saved = errno;
    (void)signo;
    stop_requested = 1;
    if (signal_write_fd >= 0) {
        const unsigned char byte = 1;
        (void)write((int)signal_write_fd, &byte, 1);
    }
    errno = saved;
}

static void serve(Client client, void *context)
{
    (void)context;
    unsigned char data[HTTP_MAX_HEADER_BYTES];
    char response[HTTP_RESPONSE_CAP];
    size_t length = 0;
    int status = io_read_request(client.fd, data, &length, client.deadline_ms);
    if (status <= 0) return;
    HttpRequest request;
    (void)http_parse(data, length, &request);
    size_t response_length = http_response(&request, status, response, sizeof(response));
    if (response_length != 0)
        (void)io_send_all(client.fd, response, response_length, client.deadline_ms);
}

static void reject_full(int fd)
{
    const HttpRequest request = {0, "/"};
    char response[HTTP_RESPONSE_CAP];
    size_t length = http_response(&request, 503, response, sizeof(response));
    int64_t now = io_now_ms();
    /* Never let an overloaded peer monopolize the accepting thread. */
    if (now >= 0 && now <= INT64_MAX - 10)
        (void)io_send_all(fd, response, length, now + 10);
}

int server_run(const ServerConfig *config)
{
    int listener = -1, wake[2] = {-1, -1}, result = 1, pool_ready = 0;
    int have_int = 0, have_term = 0, have_pipe = 0;
    Pool pool;
    sigset_t blocked, previous_mask;
    struct sigaction action, previous_int, previous_term, previous_pipe;
    if (config == NULL || config->workers == 0 || config->workers > POOL_MAX_WORKERS ||
        config->queue_capacity == 0 || config->queue_capacity > POOL_MAX_QUEUE ||
        config->timeout_ms < 100 || config->timeout_ms > 10000) {
        fprintf(stderr, "invalid server configuration\n"); return 1;
    }
    (void)sigemptyset(&blocked);
    (void)sigaddset(&blocked, SIGINT);
    (void)sigaddset(&blocked, SIGTERM);
    int mask_error = pthread_sigmask(SIG_BLOCK, &blocked, &previous_mask);
    if (mask_error != 0) { fprintf(stderr, "block signals: %s\n", strerror(mask_error)); return 1; }
    stop_requested = 0;
    if (pipe(wake) != 0 || io_nonblocking(wake[0]) != 0 || io_nonblocking(wake[1]) != 0) {
        perror("shutdown pipe"); goto cleanup;
    }
    signal_write_fd = wake[1];
    memset(&action, 0, sizeof(action));
    (void)sigemptyset(&action.sa_mask);
    action.sa_handler = request_stop;
    if (sigaction(SIGINT, &action, &previous_int) != 0) { perror("SIGINT handler"); goto cleanup; }
    have_int = 1;
    if (sigaction(SIGTERM, &action, &previous_term) != 0) { perror("SIGTERM handler"); goto cleanup; }
    have_term = 1;
    action.sa_handler = SIG_IGN;
    if (sigaction(SIGPIPE, &action, &previous_pipe) != 0) { perror("SIGPIPE handler"); goto cleanup; }
    have_pipe = 1;
    listener = socket(AF_INET, SOCK_STREAM, 0);
    if (listener < 0 || io_nonblocking(listener) != 0) { perror("listener socket"); goto cleanup; }
    int reuse = 1;
    if (setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse)) != 0) {
        perror("SO_REUSEADDR"); goto cleanup;
    }
    struct sockaddr_in address;
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    if (inet_pton(AF_INET, "127.0.0.1", &address.sin_addr) != 1) {
        fprintf(stderr, "loopback address conversion failed\n"); goto cleanup;
    }
    address.sin_port = htons(config->port);
    if (bind(listener, (struct sockaddr *)&address, sizeof(address)) != 0 ||
        listen(listener, (int)(config->workers + config->queue_capacity)) != 0) {
        perror("loopback bind/listen"); goto cleanup;
    }
    socklen_t address_length = sizeof(address);
    if (getsockname(listener, (struct sockaddr *)&address, &address_length) != 0) {
        perror("bound address"); goto cleanup;
    }
    int error = pool_start(&pool, config->workers, config->queue_capacity, serve, NULL);
    if (error != 0) { fprintf(stderr, "worker startup: %s\n", strerror(error)); goto cleanup; }
    pool_ready = 1;
    /* Workers keep INT/TERM blocked. Only the accepting thread handles them. */
    mask_error = pthread_sigmask(SIG_SETMASK, &previous_mask, NULL);
    if (mask_error != 0) { fprintf(stderr, "unblock signals: %s\n", strerror(mask_error)); goto cleanup; }
    if (printf("LISTENING 127.0.0.1 %u\n", (unsigned)ntohs(address.sin_port)) < 0 || fflush(stdout) != 0) {
        perror("readiness output"); goto cleanup;
    }
    result = 0;
    while (!stop_requested) {
        struct pollfd descriptors[2] = {{listener, POLLIN, 0}, {wake[0], POLLIN, 0}};
        int ready = poll(descriptors, 2, -1);
        if (ready < 0) {
            if (errno == EINTR) continue;
            perror("accept poll"); result = 1; break;
        }
        if (stop_requested || descriptors[1].revents) break;
        if (descriptors[0].revents & (POLLERR | POLLHUP | POLLNVAL)) {
            fprintf(stderr, "listener poll failure\n"); result = 1; break;
        }
        for (unsigned burst = 0; burst < 16 && !stop_requested; ++burst) {
            int fd = accept(listener, NULL, NULL);
            if (fd < 0) {
                if (errno == EINTR) continue;
                if (errno == EAGAIN || errno == EWOULDBLOCK) break;
                perror("accept"); result = 1; stop_requested = 1; break;
            }
            int64_t now = io_now_ms();
            if (io_nonblocking(fd) != 0 || now < 0 || now > INT64_MAX - config->timeout_ms) {
                perror("accepted socket setup"); (void)close(fd); result = 1; stop_requested = 1; break;
            }
            Client client = {fd, now + config->timeout_ms};
            int submitted = pool_submit(&pool, client);
            if (submitted != POOL_OK) {
                if (submitted == POOL_FULL) reject_full(fd);
                else { fprintf(stderr, "worker queue unavailable\n"); result = 1; stop_requested = 1; }
                (void)close(fd);
            }
        }
    }
cleanup:
    /* Keep handlers from writing to a descriptor after it is closed. */
    mask_error = pthread_sigmask(SIG_BLOCK, &blocked, NULL);
    if (mask_error != 0) { fprintf(stderr, "shutdown signal mask: %s\n", strerror(mask_error)); result = 1; }
    if (listener >= 0) (void)close(listener);
    if (pool_ready) {
        int finish_error = pool_finish(&pool);
        if (finish_error != 0) { fprintf(stderr, "worker shutdown: %s\n", strerror(finish_error)); result = 1; }
    }
    if (mask_error == 0) {
        const int signals[2] = {SIGINT, SIGTERM};
        for (size_t i = 0; i < 2; ++i) {
            sigset_t pending, one;
            (void)sigemptyset(&one);
            (void)sigaddset(&one, signals[i]);
            if (sigpending(&pending) == 0 && sigismember(&pending, signals[i]) == 1) {
                int received;
                int wait_error = sigwait(&one, &received);
                if (wait_error != 0) { fprintf(stderr, "shutdown sigwait: %s\n", strerror(wait_error)); result = 1; }
            }
        }
    }
    signal_write_fd = -1;
    if (have_int) (void)sigaction(SIGINT, &previous_int, NULL);
    if (have_term) (void)sigaction(SIGTERM, &previous_term, NULL);
    if (have_pipe) (void)sigaction(SIGPIPE, &previous_pipe, NULL);
    if (wake[0] >= 0) (void)close(wake[0]);
    if (wake[1] >= 0) (void)close(wake[1]);
    mask_error = pthread_sigmask(SIG_SETMASK, &previous_mask, NULL);
    if (mask_error != 0) { fprintf(stderr, "restore signal mask: %s\n", strerror(mask_error)); result = 1; }
    return result;
}
