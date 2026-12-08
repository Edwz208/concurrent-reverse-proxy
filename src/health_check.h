#ifndef HEALTH_CHECK_H
#define HEALTH_CHECK_H

#include <sys/select.h>

#include "constants.h"
#include "backend_registry.h"

#define HEALTH_TIMEOUT_MS 2000
#define HEALTH_FAIL_THRESHOLD 3
#define HEALTH_SUCCESS_THRESHOLD 2

#define ACTIVE_HEALTH_CHECK_INTERVAL_MS 5000
#define CIRCUIT_RESET_TIME_MS 10000
#define NUM_FAILURES_TO_CIRCUIT_OPEN 5
#define HALF_OPEN_MAX_REQUESTS 2

typedef enum {
    PROBE_IDLE,
    PROBE_CONNECTING,
    PROBE_SENDING,
    PROBE_READING
} ProbeState;

typedef struct HealthProbe {
    Backend *backend;
    int fd;
    ProbeState state;

    int req_len;
    int req_len_sent;
    char req_buf[REQ_BUF_SIZE];
    
    int resp_len;
    char resp_buf[RESP_BUF_SIZE];

    struct HealthProbe *next;
    long long timeout_deadline;
    long long next_health_check;
    
} HealthProbe;

HealthProbe *create_health_probes(Backend *top);
void free_probes(HealthProbe *top);
int health_check_handle_fds(HealthProbe *top, fd_set *read_fds, fd_set *write_fds);
int health_check_add_fds(HealthProbe *top, fd_set *read_fds, fd_set *write_fds, int *maxfd);
long long health_check_next_timeout_ms(HealthProbe *top);
void record_backend_success(Backend *b);
void record_backend_failure(Backend *b);
void update_circuits(Backend *top);
long long circuit_next_timeout_ms(Backend *top);

#endif