#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <strings.h>
#include <errno.h>
#include <time.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/select.h>

#include "proxy_connection.h"
#include "socket.h"
#include "http.h"
#include "load_balancer.h"
#include "constants.h"
#include "health_check.h"

#define REQUEST_TIMEOUT 10
#define MAX_CLIENTS 128

typedef enum {
    UNUSED,
    READING_REQUEST,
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
    bool keep_alive;

    char request_id[HTTP_REQUEST_ID_SIZE];
    char method[HTTP_METHOD_SIZE];
    char route[HTTP_ROUTE_SIZE];

    char backend_host[HTTP_HOST_SIZE];
    int backend_port;

    int status_code;
    struct timespec start_time;

    time_t deadline;
} Client;

static Client clients[FD_SETSIZE];
static int active_clients = 0;
static unsigned long long next_request_id = 1;

/**
 * @brief Closes the backend socket and releases its connection slot.
 *
 * @param client The client associated with the backend connection.
 */
static void close_backend(Client *client) {
    if (client->backendfd >= 0) {
        close(client->backendfd);
        client->backendfd = -1;
    }

    if (client->backend != NULL) {
        client->backend->active_connections--;
        client->backend = NULL;
    }
}

static void log_request_completion(const Client *client) {
    struct timespec end_time;
    clock_gettime(CLOCK_MONOTONIC, &end_time);

    double duration = (end_time.tv_sec - client->start_time.tv_sec) * 1000.0 +
                      (end_time.tv_nsec - client->start_time.tv_nsec) / 1000000.0;

    printf("[Request %s] method=%s route=%s "
           "backend=%s:%d status=%d duration=%.2fms\n",
           client->request_id, client->method[0] ? client->method : "-",
           client->route[0] ? client->route : "-",
           client->backend_host[0] ? client->backend_host : "-", client->backend_port,
           client->status_code, duration);

    fflush(stdout);
}

/**
 * @brief Logs the request and resets client state for the next keep-alive request.
 *
 * @param fd The active client socket descriptor.
 */
static void reset_client_for_next_request(int fd) {
    Client *client = &clients[fd];

    log_request_completion(client);
    close_backend(client);

    memset(client, 0, sizeof(*client));
    client->state = READING_REQUEST;
    client->backendfd = -1;
    snprintf(client->request_id, sizeof(client->request_id), "%06llu", next_request_id++);
    clock_gettime(CLOCK_MONOTONIC, &client->start_time);
    client->deadline = time(NULL) + REQUEST_TIMEOUT;
}

/**
 * @brief Logs the request and releases all associated connections.
 *
 * @param fd The active client socket descriptor.
 */
static void close_client(int fd) {
    Client *client = &clients[fd];

    log_request_completion(client);

    close_backend(client);
    close(fd);

    memset(client, 0, sizeof(*client));

    client->state = UNUSED;
    client->backendfd = -1;

    active_clients--;
}

/**
 * @brief Prepares an HTTP error response for the client.
 *
 * @param fd The active client socket descriptor.
 * @param code The HTTP status code.
 * @param reason The HTTP reason phrase.
 *
 * @note If a response has already started, the connection is closed.
 */
static void error_response(int fd, int code, const char *reason) {
    Client *client = &clients[fd];

    close_backend(client);

    if (client->response_started) {
        close_client(fd);
        return;
    }

    client->status_code = code;
    client->keep_alive = false;
    char request_id[sizeof(client->request_id)];
    snprintf(request_id, sizeof(request_id), "%s", client->request_id);
    client->response_len = snprintf(client->response, sizeof(client->response),
                                    "HTTP/1.1 %d %s\r\n"
                                    "X-Request-ID: %s\r\n"
                                    "Content-Length: 0\r\n"
                                    "Connection: close\r\n\r\n",
                                    code, reason, request_id);

    client->response_sent = 0;
    client->state = SENDING_RESPONSE;
    client->deadline = time(NULL) + REQUEST_TIMEOUT;
}

/**
 * @brief Prepares a default HTTP 404 response when no backend matches the requested route.
 *
 * @param fd The active client socket descriptor.
 */
static void default_response(int fd) {
    Client *client = &clients[fd];
    const char *body = "Route not found\n";
    char *conn;
    if (client->keep_alive) {
        conn = "keep-alive";
    }
    else {
        conn = "close";
    }

    client->status_code = 404;
    char request_id[sizeof(client->request_id)];
    snprintf(request_id, sizeof(request_id), "%s", client->request_id);
    client->response_len = snprintf(client->response, sizeof(client->response),
                                    "HTTP/1.1 404 Not Found\r\n"
                                    "X-Request-ID: %s\r\n"
                                    "Content-Length: %lu\r\n"
                                    "Connection: %s\r\n\r\n"
                                    "%s",
                                    request_id, strlen(body), conn, body);

    client->response_sent = 0;
    client->state = SENDING_RESPONSE;
    client->deadline = time(NULL) + REQUEST_TIMEOUT;
}

/**
 * @brief Initiates a non-blocking connection to the selected backend.
 *
 * @param fd The active client socket descriptor.
 * @param backend The selected backend.
 *
 * @note Preconditions:
 * - backend must point to an available backend.
 * - backend must contain a valid IPv4 address and port.
 */
static void start_backend(int fd, Backend *backend) {
    Client *client = &clients[fd];

    snprintf(client->backend_host, sizeof(client->backend_host), "%s", backend->host);

    client->backend_port = backend->port;

    int soc = socket(AF_INET, SOCK_STREAM, 0);

    if (soc < 0) {
        error_response(fd, 503, "Service Unavailable");
        return;
    }

    if (soc >= FD_SETSIZE || set_nonblocking(soc) < 0) {
        close(soc);
        error_response(fd, 503, "Service Unavailable");
        return;
    }

    struct sockaddr_in addr;

    memset(&addr, 0, sizeof(addr));

    addr.sin_family = AF_INET;
    addr.sin_port = htons(backend->port);

    if (inet_pton(AF_INET, backend->host, &addr.sin_addr) != 1) {
        close(soc);
        error_response(fd, 503, "Service Unavailable");
        return;
    }

    int result = connect(soc, (struct sockaddr *)&addr, sizeof(addr));

    if (result < 0 && errno != EINPROGRESS) {
        close(soc);
        record_backend_failure(backend);
        error_response(fd, 503, "Service Unavailable");
        return;
    }

    client->backendfd = soc;
    client->backend = backend;

    backend->active_connections++;

    if (result == 0)
        client->state = SENDING_REQUEST;
    else
        client->state = CONNECTING_BACKEND;

    printf("[Request %s] Selected backend: %s:%d, active=%d\n",
           client->request_id, backend->host, backend->port, backend->active_connections);
}

/**
 * @brief Reads and processes incoming HTTP request data.
 *
 * @param fd The active client socket descriptor.
 * @param head The head of the backend registry.
 *
 * @note Waits for a complete request before selecting a backend.
 */
static void read_request(int fd, Backend *head) {
    Client *client = &clients[fd];

    int room = REQ_BUF_SIZE - client->request_len - 1;

    if (room <= 0) {
        error_response(fd, 413, "Content Too Large");
        return;
    }

    ssize_t n = read(fd, client->request + client->request_len, room);

    if (n < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)
            return;
        close_client(fd);
        return;
    }

    if (n == 0) {
        close_client(fd);
        return;
    }

    client->request_len += n;
    client->request[client->request_len] = '\0';

    int header_end = find_header_end(client->request, client->request_len);

    if (header_end < 0)
        return;

    HttpRequest request;

    if (parse_request_line(client->request, &request) < 0) {
        error_response(fd, 400, "Bad Request");
        return;
    }

    char *length = parse_header(client->request, "Content-Length:", 15);

    long body_len = 0;

    if (length != NULL) {
        char *end;
        errno = 0;

        body_len = strtol(length, &end, 10);

        int invalid = errno == ERANGE || end == length || *end != '\0' || body_len < 0;

        free(length);

        if (invalid) {
            error_response(fd, 400, "Bad Request");
            return;
        }
    }

    if (body_len > REQ_BUF_SIZE - header_end - 1) {
        error_response(fd, 413, "Content Too Large");
        return;
    }

    int total = header_end + (int)body_len;

    if (client->request_len < total)
        return;

    client->request_len = total;
    client->request[total] = '\0';

    snprintf(client->method, sizeof(client->method), "%s", request.method);

    snprintf(client->route, sizeof(client->route), "%s", request.route);

    client->keep_alive = true;
    char *conn_header = parse_header(client->request, "Connection:", 11);
    if (conn_header != NULL) {
        if (strcmp(conn_header, "close") == 0) {
            client->keep_alive = false;
        }
        free(conn_header);
    }

    if (http_set_request_id(client->request, &client->request_len, REQ_BUF_SIZE, header_end,
                            client->request_id) < 0) {
        error_response(fd, 400, "Bad Request");
        return;
    }

    printf("[Request %s] %s %s\n", client->request_id, client->method, client->route);

    if (!has_matching_backend(head, client->route)) {
        printf("[Request %s] No matching backend for route %s (sending default 404)\n",
               client->request_id, client->route);
        default_response(fd);
        return;
    }

    Backend *backend = select_backend(head, client->route);

    if (backend == NULL) {
        printf("[Request %s] No available backend for route %s (sending 503)\n",
               client->request_id, client->route);
        error_response(fd, 503, "Service Unavailable");
        return;
    }

    start_backend(fd, backend);
}

/**
 * @brief Checks the result of a non-blocking backend connection.
 *
 * @param fd The active client socket descriptor.
 *
 * @note Transitions to SENDING_REQUEST on success.
 */
static void finish_connect(int fd) {
    Client *client = &clients[fd];

    int error = 0;
    socklen_t len = sizeof(error);

    if (getsockopt(client->backendfd, SOL_SOCKET, SO_ERROR, &error, &len) < 0 || error != 0) {
        record_backend_failure(client->backend);
        error_response(fd, 503, "Service Unavailable");
        return;
    }

    client->state = SENDING_REQUEST;
}

/**
 * @brief Sends buffered request data to the backend.
 *
 * @param fd The active client socket descriptor.
 *
 * @note Supports partial writes across event loop iterations.
 */
static void send_request(int fd) {
    Client *client = &clients[fd];

    ssize_t n = write(client->backendfd, client->request + client->request_sent,
                      client->request_len - client->request_sent);

    if (n < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)
            return;
        record_backend_failure(client->backend);
        error_response(fd, 502, "Bad Gateway");
        return;
    }

    if (n == 0) {
        fprintf(stderr, "[Request %s] Backend write returned zero\n", client->request_id);
        record_backend_failure(client->backend);
        error_response(fd, 502, "Bad Gateway");
        return;
    }
    client->request_sent += n;

    if (client->request_sent == client->request_len)
        client->state = READING_RESPONSE;
}

/**
 * @brief Reads backend response data and processes HTTP headers.
 *
 * @param fd The active client socket descriptor.
 *
 * @note Inserts the request ID before forwarding the response.
 */
static void read_response(int fd) {
    Client *client = &clients[fd];

    if (client->response_started) {
        client->response_len = 0;
    }

    int room = RESP_BUF_SIZE - client->response_len - 1;

    if (room <= 0) {
        error_response(fd, 502, "Bad Gateway");
        return;
    }

    ssize_t n = read(client->backendfd, client->response + client->response_len, room);

    if (n < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) {
            return;
        }
        record_backend_failure(client->backend);
        fprintf(stderr, "[Request %s] Backend read failed: %s\n", client->request_id,
                strerror(errno));
        error_response(fd, 502, "Bad Gateway");
        return;
    }

    if (n == 0) {
        if (!client->response_started) {
            record_backend_failure(client->backend);
            error_response(fd, 502, "Bad Gateway");
        } else if (client->keep_alive) {
            reset_client_for_next_request(fd);
        } else {
            close_client(fd);
        }

        return;
    }

    client->response_len += n;
    client->response[client->response_len] = '\0';

    if (!client->response_started) {
        int header_end = find_header_end(client->response, client->response_len);

        if (header_end < 0) {
            return;
        }

        if (sscanf(client->response, "HTTP/%*s %d", &client->status_code) != 1 ||
            client->status_code < 100 || client->status_code > 599) {
            record_backend_failure(client->backend);
            error_response(fd, 502, "Bad Gateway");
            return;
        }
        if (client->status_code >= 500) {
            record_backend_failure(client->backend);
        } else {
            record_backend_success(client->backend);
        }

        if (http_replace_request_id(client->response, &client->response_len, RESP_BUF_SIZE,
                                    header_end, client->request_id) < 0) {
            error_response(fd, 502, "Bad Gateway");
            return;
        }

        if (client->keep_alive) {
            int new_header_end = find_header_end(client->response, client->response_len);
            if (new_header_end < 0 ||
                http_replace_connection_header(client->response, &client->response_len,
                                               RESP_BUF_SIZE, new_header_end, "keep-alive") < 0) {
                error_response(fd, 502, "Bad Gateway");
                return;
            }
        }
    }

    client->response_sent = 0;
    client->state = SENDING_RESPONSE;
}

/**
 * @brief Sends buffered response data to the client.
 *
 * @param fd The active client socket descriptor.
 *
 * @note Supports partial writes across event loop iterations.
 */
static void send_response(int fd) {
    Client *client = &clients[fd];

    ssize_t n = write(fd, client->response + client->response_sent,
                      client->response_len - client->response_sent);

    if (n < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)
            return;

        close_client(fd);
        return;
    }

    if (n == 0) {
        close_client(fd);
        return;
    }

    client->response_started = 1;
    client->response_sent += n;

    if (client->response_sent == client->response_len) {
        if (client->backendfd < 0) {
            if (client->keep_alive) {
                reset_client_for_next_request(fd);
            } else {
                close_client(fd);
            }
        } else {
            client->response_len = 0;
            client->response_sent = 0;
            client->state = READING_RESPONSE;
        }
    }
}

int proxy_prepare_fds(fd_set *read_fds, fd_set *write_fds, int maxfd) {
    for (int fd = 0; fd < FD_SETSIZE; fd++) {
        Client *client = &clients[fd];

        if (client->state == UNUSED)
            continue;

        if (fd > maxfd)
            maxfd = fd;

        int backendfd = client->backendfd;

        if (backendfd > maxfd)
            maxfd = backendfd;

        switch (client->state) {
        case READING_REQUEST:
            FD_SET(fd, read_fds);
            break;

        case CONNECTING_BACKEND:
        case SENDING_REQUEST:
            FD_SET(backendfd, write_fds);
            break;

        case READING_RESPONSE:
            FD_SET(backendfd, read_fds);
            break;

        case SENDING_RESPONSE:
            FD_SET(fd, write_fds);
            break;

        default:
            break;
        }
    }
    return maxfd;
}

void proxy_accept_client(int listenfd) {
    int fd = accept(listenfd, NULL, NULL);

    if (fd >= 0) {
        if (fd >= FD_SETSIZE || active_clients >= MAX_CLIENTS) {
            char req_id[HTTP_REQUEST_ID_SIZE];
            snprintf(req_id, sizeof(req_id), "%06llu", next_request_id++);
            const char *body = "Service Unavailable\n";
            char resp[256];
            int len = snprintf(resp, sizeof(resp),
                               "HTTP/1.1 503 Service Unavailable\r\n"
                               "X-Request-ID: %s\r\n"
                               "Content-Length: %lu\r\n"
                               "Connection: close\r\n\r\n"
                               "%s",
                               req_id, strlen(body), body);
            if (len > 0) {
                ssize_t ignored = write(fd, resp, (size_t)len);
                (void)ignored;
            }
            printf("[Request %s] Backpressure: rejected client fd=%d (active=%d, max=%d)\n",
                   req_id, fd, active_clients, MAX_CLIENTS);
            fflush(stdout);
            close(fd);
        } else if (set_nonblocking(fd) < 0) {
            close(fd);
        } else {
            Client *client = &clients[fd];

            memset(client, 0, sizeof(*client));

            client->state = READING_REQUEST;
            client->backendfd = -1;

            snprintf(client->request_id, sizeof(client->request_id), "%06llu", next_request_id++);

            clock_gettime(CLOCK_MONOTONIC, &client->start_time);

            client->deadline = time(NULL) + REQUEST_TIMEOUT;
            active_clients++;

            printf("[Request %s] Client connected: fd=%d\n", client->request_id, fd);
        }
    }
}

void proxy_process_connections(fd_set *read_fds, fd_set *write_fds, Backend *head) {
    for (int fd = 0; fd < FD_SETSIZE; fd++) {
        Client *client = &clients[fd];

        if (client->state == UNUSED)
            continue;

        if (time(NULL) >= client->deadline) {
            if (client->state == SENDING_RESPONSE) {
                close_client(fd);
            }
            else if (client->state == READING_REQUEST) {
                error_response(fd, 408, "Request Timeout");
            }
            else {
                record_backend_failure(client->backend);
                error_response(fd, 504, "Gateway Timeout");
            }
            continue;
        }

        int backendfd = client->backendfd;

        switch (client->state) {
        case READING_REQUEST:
            if (FD_ISSET(fd, read_fds))
                read_request(fd, head);
            break;

        case CONNECTING_BACKEND:
            if (FD_ISSET(backendfd, write_fds))
                finish_connect(fd);
            break;

        case SENDING_REQUEST:
            if (FD_ISSET(backendfd, write_fds))
                send_request(fd);
            break;

        case READING_RESPONSE:
            if (FD_ISSET(backendfd, read_fds))
                read_response(fd);
            break;

        case SENDING_RESPONSE:
            if (FD_ISSET(fd, write_fds))
                send_response(fd);
            break;

        default:
            break;
        }
    }
}

void proxy_close_all(void) {
    for (int fd = 0; fd < FD_SETSIZE; fd++) {
        if (clients[fd].state != UNUSED) {
            close_client(fd);
        }
    }
}
