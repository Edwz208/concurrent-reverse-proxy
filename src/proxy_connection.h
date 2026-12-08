#ifndef PROXY_CONNECTION_H
#define PROXY_CONNECTION_H

#include <sys/select.h>
#include <stdbool.h>

#include "backend_registry.h"
#include "constants.h"

#define CLIENT_READ_TIMEOUT_MS 10000
#define KEEP_ALIVE_IDLE_TIMEOUT_MS 15000
#define PER_ATTEMPT_TIMEOUT_MS 4000
#define OVERALL_REQUEST_TIMEOUT_MS 10000
#define MAX_RETRIES 2
#define RETRY_BASE_BACKOFF_MS 200
#define RETRY_JITTER_MS 100
#define MAX_CLIENTS 128

typedef enum {
    UNUSED,
    READING_REQUEST,
    RETRY_WAIT,
    CONNECTING_BACKEND,
    SENDING_REQUEST,
    READING_RESPONSE,
    SENDING_RESPONSE
} ClientState;

typedef struct {
    ClientState state;

    int backendfd;
    Backend *backend;

    char request[REQ_BUF_SIZE];
    int request_len;
    int request_sent;

    char response[RESP_BUF_SIZE];
    int response_len;
    int response_sent;

    int response_started;
    bool has_content_length;
    long response_body_expected;
    long response_body_received;
    bool keep_alive;
    bool is_keep_alive_idle;

    char request_id[HTTP_REQUEST_ID_SIZE];
    char method[HTTP_METHOD_SIZE];
    char route[HTTP_ROUTE_SIZE];

    char backend_host[HTTP_HOST_SIZE];
    int backend_port;

    int status_code;
    struct timespec start_time;

    long long overall_deadline_ms;
    long long attempt_deadline_ms;
    long long retry_at_ms;
    int retry_count;
} Client;

/**
 * @brief Adds active connection descriptors of clients array to the select sets.
 *
 * @param read_fds The set of descriptors monitored for reading.
 * @param write_fds The set of descriptors monitored for writing.
 * @param maxfd The highest descriptor already registered.
 *
 * @return The highest descriptor after registering connections.
 */
int proxy_prepare_fds(fd_set *read_fds, fd_set *write_fds, int maxfd);

/**
 * @brief Accepts and initializes a new client connection.
 *
 * @param listenfd The listening socket descriptor.
 *
 * @note Connections exceeding the client limit are closed.
 */
void proxy_accept_client(int listenfd);

/**
 * @brief Processes ready connections and expired deadlines.
 *
 * @param read_fds Descriptors ready for reading.
 * @param write_fds Descriptors ready for writing.
 * @param head The head of the backend registry.
 */
void proxy_process_connections(fd_set *read_fds, fd_set *write_fds, Backend *head);

/**
 * @brief Computes milliseconds until the earliest client deadline or retry timer.
 *
 * @return Milliseconds until the next timeout (>= 0), or -1 if no active client timers exist.
 */
long long proxy_next_timeout_ms(void);

/**
 * @brief Closes all active client and backend connections.
 */
void proxy_close_all(void);

#endif
