#include <sys/select.h>
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <errno.h>
#include <sys/socket.h>
#include <stdbool.h>

#include "backend_registry.h"
#include "socket.h"
#include "health_check.h"
#include "http.h"

static void finish_probe(HealthProbe *p, bool ok, long long now);

void free_probes(HealthProbe *top) {
    if (top == NULL) {
        return;
    }
    HealthProbe *curr = top->next;
    while (curr != NULL) {
        // Must handle the individual fields of struct before struct iself
        if (top->fd >= 0) {
            close(top->fd);
        }
        free(top);
        top = curr;
        curr = curr->next;
    }
    if (top->fd >= 0) {
        close(top->fd);
    }
    free(top);
}

/* Every health probe starts in IDLE mode with a next_check_time properly declared
*/
HealthProbe *create_health_probes(Backend *top) {
    if (top == NULL) {
        return NULL;
    }
    HealthProbe *top_p = malloc(sizeof(HealthProbe));
    if (top_p == NULL) {
        perror("malloc");
        free(top_p);
        return NULL;
    }
    long long now = now_ms();
    top_p->backend = top;
    top_p->state = PROBE_IDLE;
    top_p->next = NULL;
    top_p->fd = -1;
    top_p->next_health_check = now + ACTIVE_HEALTH_CHECK_INTERVAL_MS;
    top = top->next;
    while (top != NULL) {
        HealthProbe *p = malloc(sizeof(HealthProbe));
        if (p == NULL) {
            perror("malloc");
            free(p);
            free_probes(top_p);
            return NULL;
        }
        p->backend = top;
        p->state = PROBE_IDLE;
        p->next_health_check = now + ACTIVE_HEALTH_CHECK_INTERVAL_MS;
        p->next = top_p;
        p->fd = -1;
        top_p = p;
        top = top->next;
    }
    return top_p;
}

int health_check_add_fds(HealthProbe *top, fd_set *read_fds, fd_set *write_fds, int *maxfd) {
    long long now = now_ms();

    for (HealthProbe *p = top; p != NULL; p = p->next) {
        // Time to check again 
        if (p->state == PROBE_IDLE && p->next_health_check <= now) {
            int fd;
            int connected = 0;
            if ((fd = connect_nonblocking(p->backend->port, p->backend->host, &connected)) == -1) {
                // Failed to connect immediately
                finish_probe(p, false, now);
                continue;
            }
            else {
                p->fd = fd;
                if (connected == 1) {
                    p->state = PROBE_SENDING;
                }
                else {
                    p->state = PROBE_CONNECTING;
                }
                p->req_len = snprintf(p->req_buf, sizeof(p->req_buf),
                                        "GET /health HTTP/1.1\r\nHost: %s:%d\r\nConnection: close\r\n\r\n",
                                        p->backend->host, p->backend->port);
                p->req_len_sent = 0;
                p->resp_len = 0;
                p->timeout_deadline = now + HEALTH_TIMEOUT_MS;
            }

        }

        if (p->state == PROBE_CONNECTING || p->state == PROBE_SENDING) {
            FD_SET(p->fd, write_fds);
            if (*maxfd < p->fd) {
                *maxfd = p->fd;
            }
        }
        else if (p->state == PROBE_READING) {
            FD_SET(p->fd, read_fds);
            if (*maxfd < p->fd) {
                *maxfd = p->fd;
            }
        }

    }
    return 0;
}

static void finish_probe(HealthProbe *p, bool ok, long long now) {
    if (p->fd >= 0) {
        close(p->fd);
        p->fd = -1;
    }
    p->state = PROBE_IDLE;
    p->next_health_check = now + ACTIVE_HEALTH_CHECK_INTERVAL_MS;

    Backend *b = p->backend;
    if (ok) {
        b->consecutive_health_failures = 0;
        b->consecutive_health_successes++;
        if (b->status == UNHEALTHY && b->consecutive_health_successes >= HEALTH_SUCCESS_THRESHOLD) {
            b->status = HEALTHY;
            if (b->circuit == CIRCUIT_CLOSED) {
                b->draining = false;
            }
            printf("[Health] Backend %s:%d is now HEALTHY\n", b->host, b->port);
        }
    } else {
        b->consecutive_health_successes = 0;
        b->consecutive_health_failures++;
        if (b->status != UNHEALTHY && b->consecutive_health_failures >= HEALTH_FAIL_THRESHOLD) {
            b->status = UNHEALTHY;
            b->draining = true;
            printf("[Health] Backend %s:%d marked UNHEALTHY\n", b->host, b->port);
        }
    }
}

int health_check_handle_fds(HealthProbe *top, fd_set *read_fds, fd_set *write_fds) {
    long long now = now_ms();

    for (HealthProbe *p = top; p != NULL; p = p->next) {
        if (p->state == PROBE_IDLE || p->fd < 0) {
            continue;
        }

        // Check probe timeout first
        if (now >= p->timeout_deadline) {
            finish_probe(p, false, now);
            continue;
        }

        // Finish non-blocking connect
        if (p->state == PROBE_CONNECTING && FD_ISSET(p->fd, write_fds)) {
            int err = 0;
            socklen_t len = sizeof(err);
            if (getsockopt(p->fd, SOL_SOCKET, SO_ERROR, &err, &len) < 0 || err != 0) {
                finish_probe(p, false, now);
            } else {
                p->state = PROBE_SENDING;
            }
        }
        // Send GET /health request
        else if (p->state == PROBE_SENDING && FD_ISSET(p->fd, write_fds)) {
            ssize_t n = write(p->fd, p->req_buf + p->req_len_sent,
                              p->req_len - p->req_len_sent);
            if (n < 0) {
                if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) {
                    continue;
                }
                finish_probe(p, false, now);
            } else if (n == 0) {
                finish_probe(p, false, now);
            } else {
                p->req_len_sent += n;
                if (p->req_len_sent == p->req_len) {
                    p->state = PROBE_READING;
                }
            }
        }
        // Read response and check HTTP status line
        else if (p->state == PROBE_READING && FD_ISSET(p->fd, read_fds)) {
            int room = (int)sizeof(p->resp_buf) - p->resp_len - 1;
            if (room <= 0) {
                finish_probe(p, false, now);
                continue;
            }
            ssize_t n = read(p->fd, p->resp_buf + p->resp_len, room);
            if (n < 0) {
                if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) {
                    continue;
                }
                finish_probe(p, false, now);
            } else if (n == 0) {
                // Closed before we saw a valid status line
                finish_probe(p, false, now);
            } else {
                p->resp_len += n;
                p->resp_buf[p->resp_len] = '\0';

                // As soon as the first line with status arrives, parse it
                if (find_network_newline(p->resp_buf, p->resp_len) > 0) {
                    HttpResponse resp;
                    bool ok = (parse_response_line(p->resp_buf, &resp) == 0 &&
                               resp.status_code == 200);
                    finish_probe(p, ok, now);
                }
            }
        }
    }
    return 0;
}

long long health_check_next_timeout_ms(HealthProbe *top) {
    if (top == NULL) {
        return -1;
    }
    long long now = now_ms();
    long long earliest = -1;
    for (HealthProbe *p = top; p != NULL; p = p->next) {
        long long target = (p->state == PROBE_IDLE) ? p->next_health_check : p->timeout_deadline;
        long long rem = target - now;
        if (rem < 0) {
            rem = 0;
        }
        if (earliest == -1 || rem < earliest) {
            earliest = rem;
        }
    }
    return earliest;
}

void record_backend_success(Backend *b) {
    if (b == NULL) {
        return;
    }
    b->passive_failures = 0;

    if (b->circuit == CIRCUIT_HALF_OPEN) {
        b->half_open_successes++;
        if (b->half_open_successes >= HALF_OPEN_MAX_REQUESTS) {
            b->circuit = CIRCUIT_CLOSED;
            if (b->status != UNHEALTHY) {
                b->draining = false;
            }
            b->half_open_requests = 0;
            b->half_open_successes = 0;
            printf("Backend %s:%d CLOSED (recovered)\n", b->host, b->port);
        }
    }
}

/* Used on failures involving connections, write or reads errors/incomplete messages, invalid backend response, and
 * backend 5xx responses.
*/
void record_backend_failure(Backend *b) {
    if (b == NULL) {
        return;
    }
    long long now = now_ms();

    if (b->circuit == CIRCUIT_HALF_OPEN) {
        // Any failure in HALF_OPEN immediately re-opens the circuit
        b->circuit = CIRCUIT_OPEN;
        b->draining = true;
        b->half_open_requests = 0;
        b->half_open_successes = 0;
        b->circuit_reset_time = now + CIRCUIT_RESET_TIME_MS;
        printf("Backend %s:%d opened again from HALF_OPEN\n", b->host, b->port);
        return;
    }

    if (b->circuit == CIRCUIT_CLOSED) {
        b->passive_failures++;
        if (b->passive_failures >= NUM_FAILURES_TO_CIRCUIT_OPEN) {
            b->circuit = CIRCUIT_OPEN;
            b->draining = true;
            b->passive_failures = 0;
            b->circuit_reset_time = now + CIRCUIT_RESET_TIME_MS;
            printf("Backend %s:%d OPENED (cooldown %dms)\n",
                   b->host, b->port, CIRCUIT_RESET_TIME_MS);
        }
    }
}

void update_circuits(Backend *top) {
    long long now = now_ms();
    // Search for whether a backend triggered circuit reset
    for (Backend *b = top; b != NULL; b = b->next) {
        if (b->circuit == CIRCUIT_OPEN && now >= b->circuit_reset_time) {
            b->circuit = CIRCUIT_HALF_OPEN;
            b->half_open_requests = 0;
            b->half_open_successes = 0;
            printf("Backend %s:%d HALF_OPEN (allowing %d test requests)\n",
                   b->host, b->port, HALF_OPEN_MAX_REQUESTS);
        }
    }
}

long long circuit_next_timeout_ms(Backend *top) {
    long long now = now_ms();
    long long earliest = -1;
    for (Backend *b = top; b != NULL; b = b->next) {
        if (b->circuit == CIRCUIT_OPEN) {
            long long rem = b->circuit_reset_time - now;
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
