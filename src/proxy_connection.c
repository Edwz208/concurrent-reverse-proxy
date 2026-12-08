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
#include "health_check.h"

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
    if (client->method[0] == '\0' && client->status_code == 0 && client->request_len == 0) {
        return; // clean idle disconnect (e.g., after keep-alive)
    }

    struct timespec end_time;
    clock_gettime(CLOCK_MONOTONIC, &end_time);

    double duration = (end_time.tv_sec - client->start_time.tv_sec) * 1000.0 +
                      (end_time.tv_nsec - client->start_time.tv_nsec) / 1000000.0;

    if (client->backend_host[0] != '\0') {
        printf("[Request %s] method=%s route=%s backend=%s:%d status=%d duration=%.2fms\n",
               client->request_id, client->method,
               client->route, client->backend_host, client->backend_port,
               client->status_code, duration);
    } else {
        // Happens when start_backeknd() was never called, such as an unknown route
        printf("[Request %s] method=%s route=%s backend=- status=%d duration=%.2fms\n",
               client->request_id, client->method,
               client->route, client->status_code, duration);
    }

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
    client->is_keep_alive_idle = true;
    snprintf(client->request_id, sizeof(client->request_id), "%06llu", next_request_id++);
    clock_gettime(CLOCK_MONOTONIC, &client->start_time);
    client->attempt_deadline_ms = now_ms() + KEEP_ALIVE_IDLE_TIMEOUT_MS;
    client->overall_deadline_ms = 0;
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
    client->attempt_deadline_ms = now_ms() + CLIENT_READ_TIMEOUT_MS;
    client->overall_deadline_ms = 0;
}

/**
 * @brief Handles a backend failure with bounded retries/failover or graceful draining flush.
 *
 * @param fd The active client socket descriptor.
 * @param fallback_code HTTP status code to return if retries are exhausted.
 * @param fallback_reason HTTP reason phrase for fallback_code.
 */
static void handle_backend_failure(int fd, int fallback_code, const char *fallback_reason) {
    Client *client = &clients[fd];

    if (client->backend != NULL) {
        record_backend_failure(client->backend);
        close_backend(client);
    }

    if (client->response_started) {
        int remaining = client->response_len - client->response_sent;
        client->keep_alive = false;
        if (remaining > 0) {
            printf("[Request %s] Backend failed mid-response; flushing %d remaining bytes\n",
                   client->request_id, remaining);
            client->state = SENDING_RESPONSE;
            client->attempt_deadline_ms = now_ms() + CLIENT_READ_TIMEOUT_MS;
        } else {
            printf("[Request %s] Backend failed after headers sent; closing client\n",
                   client->request_id);
            close_client(fd);
        }
        return;
    }

    long long now = now_ms();
    if (client->retry_count < MAX_RETRIES && now < client->overall_deadline_ms) {
        long long backoff =
            (RETRY_BASE_BACKOFF_MS << client->retry_count) + (rand() % (RETRY_JITTER_MS + 1));
        if (now + backoff < client->overall_deadline_ms) {
            client->retry_count++;
            client->retry_at_ms = now + backoff;
            client->request_sent = 0;
            client->response_len = 0;
            client->response_sent = 0;
            client->has_content_length = false;
            client->response_body_expected = 0;
            client->response_body_received = 0;
            client->state = RETRY_WAIT;
            printf("[Request %s] Scheduling retry %d/%d in %lldms (%d %s)\n",
                   client->request_id, client->retry_count, MAX_RETRIES, backoff,
                   fallback_code, fallback_reason);
            return;
        }
    }

    error_response(fd, fallback_code, fallback_reason);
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
    client->attempt_deadline_ms = now_ms() + CLIENT_READ_TIMEOUT_MS;
    client->overall_deadline_ms = 0;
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

    int connected = 0;
    int soc = connect_nonblocking(backend->port, backend->host, &connected);
    if (soc < 0) { // Means that failed
        record_backend_failure(backend);
        handle_backend_failure(fd, 503, "Service Unavailable");
        return;
    }
    if (soc >= FD_SETSIZE) {
        close(soc);
        error_response(fd, 503, "Service Unavailable");
        return;
    }
    // At this point could have instantly connected or still waiting

    client->backendfd = soc;
    client->backend = backend;
    backend->active_connections++;
    client->attempt_deadline_ms = now_ms() + PER_ATTEMPT_TIMEOUT_MS; // Connect + sending + reading 
    if (connected == 1) {
        client->state = SENDING_REQUEST;
    }
    else {
        client->state = CONNECTING_BACKEND;
    }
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

    if (client->is_keep_alive_idle) {
        client->is_keep_alive_idle = false;
        clock_gettime(CLOCK_MONOTONIC, &client->start_time);
        client->attempt_deadline_ms = now_ms() + CLIENT_READ_TIMEOUT_MS;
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

    client->overall_deadline_ms = now_ms() + OVERALL_REQUEST_TIMEOUT_MS;
    client->retry_count = 0;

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
        handle_backend_failure(fd, 503, "Service Unavailable");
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
        handle_backend_failure(fd, 502, "Bad Gateway");
        return;
    }

    if (n == 0) {
        fprintf(stderr, "[Request %s] Backend write returned zero\n", client->request_id);
        handle_backend_failure(fd, 502, "Bad Gateway");
        return;
    }
    client->request_sent += n;

    if (client->request_sent == client->request_len)
        client->state = READING_RESPONSE;
}

/**
 * @brief Parses Content-Length from HTTP response headers (case-insensitive).
 *
 * @param headers Buffer containing the HTTP response headers.
 * @param header_end Byte offset immediately after "\r\n\r\n".
 * @param has_cl The value to set to true if Content-Length is present.
 * @param content_length Output parsed non-negative Content-Length value.
 *
 * @return 0 on success (present or absent), -1 if an error occured.
 */
static int parse_response_content_length(const char *headers, int header_end,
                                         bool *has_cl, long *content_length) {
    *has_cl = false;
    *content_length = 0;

    const char *line = strstr(headers, "\r\n");
    if (line == NULL || line >= headers + header_end) {
        return 0;
    }
    line += 2;

    while (line < headers + header_end - 2) {
        const char *end = strstr(line, "\r\n");
        if (end == NULL || end > headers + header_end - 2) {
            break;
        }
        if (strncasecmp(line, "Content-Length:", 15) == 0) {
            const char *val = line + 15;
            while (val < end && (*val == ' ' || *val == '\t')) {
                val++;
            }
            size_t len = (size_t)(end - val);
            if (len == 0 || len >= 32) {
                return -1;
            }
            char num_buf[32];
            memcpy(num_buf, val, len);
            num_buf[len] = '\0';

            char *endptr = NULL;
            errno = 0;
            long parsed = strtol(num_buf, &endptr, 10);
            if (errno == ERANGE || endptr == num_buf || *endptr != '\0' || parsed < 0) {
                return -1;
            }

            *has_cl = true;
            *content_length = parsed;
            return 0;
        }
        line = end + 2;
    }

    return 0;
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

    if (client->response_started && client->has_content_length) {
        long remaining = client->response_body_expected - client->response_body_received;
        if (remaining <= 0) {
            close_backend(client);
            if (client->keep_alive) {
                reset_client_for_next_request(fd);
            } else {
                close_client(fd);
            }
            return;
        }
        if (remaining < room) {
            room = (int)remaining;
        }
    }

    if (room <= 0) {
        error_response(fd, 502, "Bad Gateway");
        return;
    }

    ssize_t n = read(client->backendfd, client->response + client->response_len, room);

    if (n < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) {
            return;
        }
        fprintf(stderr, "[Request %s] Backend read failed: %s\n", client->request_id,
                strerror(errno));
        handle_backend_failure(fd, 502, "Bad Gateway");
        return;
    }

    if (n == 0) {
        if (!client->response_started) {
            handle_backend_failure(fd, 502, "Bad Gateway");
        } else if (client->has_content_length &&
                   client->response_body_received < client->response_body_expected) {
            handle_backend_failure(fd, 502, "Bad Gateway");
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
            handle_backend_failure(fd, 502, "Bad Gateway");
            return;
        }
        if (parse_response_content_length(client->response, header_end,
                                          &client->has_content_length,
                                          &client->response_body_expected) < 0) {
            handle_backend_failure(fd, 502, "Bad Gateway");
            return;
        }
        if (client->status_code >= 500) {
            if (client->retry_count < MAX_RETRIES && now_ms() < client->overall_deadline_ms) {
                handle_backend_failure(fd, client->status_code, "Service Unavailable");
                return;
            }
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

        if (client->has_content_length) {
            int final_header_end = find_header_end(client->response, client->response_len);
            if (final_header_end < 0) {
                error_response(fd, 502, "Bad Gateway");
                return;
            }
            long body_in_buf = client->response_len - final_header_end;
            if (body_in_buf > client->response_body_expected) {
                body_in_buf = client->response_body_expected;
                client->response_len = final_header_end + (int)body_in_buf;
                client->response[client->response_len] = '\0';
            }
            client->response_body_received = body_in_buf;
            if (client->response_body_received >= client->response_body_expected) {
                close_backend(client);
            }
        }
    } else if (client->has_content_length) {
        client->response_body_received += n;
        if (client->response_body_received >= client->response_body_expected) {
            close_backend(client);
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

            client->attempt_deadline_ms = now_ms() + CLIENT_READ_TIMEOUT_MS;
            client->overall_deadline_ms = 0;
            active_clients++;

            printf("[Request %s] Client connected: fd=%d\n", client->request_id, fd);
        }
    }
}

void proxy_process_connections(fd_set *read_fds, fd_set *write_fds, Backend *head) {
    long long now = now_ms();

    for (int fd = 0; fd < FD_SETSIZE; fd++) {
        Client *client = &clients[fd];

        if (client->state == UNUSED)
            continue;

        if (client->state == READING_REQUEST) {
            if (now >= client->attempt_deadline_ms) {
                if (client->is_keep_alive_idle) {
                    printf("[Request %s] Keep-alive idle timeout expired; closing fd=%d\n",
                           client->request_id, fd);
                    close_client(fd);
                } else {
                    error_response(fd, 408, "Request Timeout");
                }
                continue;
            }
            if (FD_ISSET(fd, read_fds))
                read_request(fd, head);
            continue;
        }

        if (client->state == RETRY_WAIT) {
            if (now >= client->overall_deadline_ms) {
                error_response(fd, 504, "Gateway Timeout");
            } else if (now >= client->retry_at_ms) {
                Backend *backend = select_backend(head, client->route);
                if (backend == NULL) {
                    handle_backend_failure(fd, 503, "Service Unavailable");
                } else {
                    start_backend(fd, backend);
                }
            }
            continue;
        }

        if (client->state == SENDING_RESPONSE) {
            if (now >= client->attempt_deadline_ms) {
                close_client(fd);
                continue;
            }
            if (FD_ISSET(fd, write_fds))
                send_response(fd);
            continue;
        }

        if (client->overall_deadline_ms > 0 && now >= client->overall_deadline_ms) {
            printf("[Request %s] Overall request timeout expired\n", client->request_id);
            if (client->backend != NULL) {
                record_backend_failure(client->backend);
                close_backend(client);
            }
            if (client->response_started && client->response_len > client->response_sent) {
                client->keep_alive = false;
                client->state = SENDING_RESPONSE;
                client->attempt_deadline_ms = now + CLIENT_READ_TIMEOUT_MS;
            } else {
                error_response(fd, 504, "Gateway Timeout");
            }
            continue;
        }

        if (now >= client->attempt_deadline_ms) {
            printf("[Request %s] Per-attempt backend timeout expired\n", client->request_id);
            handle_backend_failure(fd, 504, "Gateway Timeout");
            continue;
        }

        int backendfd = client->backendfd;

        switch (client->state) {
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

        default:
            break;
        }
    }
}

long long proxy_next_timeout_ms(void) {
    long long now = now_ms();
    long long earliest = -1;

    for (int fd = 0; fd < FD_SETSIZE; fd++) {
        Client *client = &clients[fd];
        if (client->state == UNUSED) {
            continue;
        }

        long long target = -1;
        if (client->state == RETRY_WAIT) {
            target = client->retry_at_ms;
            if (client->overall_deadline_ms > 0 && client->overall_deadline_ms < target) {
                target = client->overall_deadline_ms;
            }
        } else {
            target = client->attempt_deadline_ms;
            if (client->overall_deadline_ms > 0 && client->overall_deadline_ms < target) {
                target = client->overall_deadline_ms;
            }
        }

        if (target >= 0) {
            long long rem = target - now;
            if (rem < 0) {
                rem = 0;
            }
            if (earliest == -1 || rem < earliest) {
                earliest = rem;
            }
        }
    }

    return earliest;
}

void proxy_close_all(void) {
    for (int fd = 0; fd < FD_SETSIZE; fd++) {
        if (clients[fd].state != UNUSED) {
            close_client(fd);
        }
    }
}
