#ifndef BACKEND_REG_H
#define BACKEND_REG_H

#include <time.h>

#include "../src/http.h"

#define ACTIVE_HEALTH_CHECK_INTERVAL 5 // seconds
#define CIRCUIT_RESET_TIME 10 // seconds
#define NUM_FAILURES_TO_CIRCUIT_OPEN 5

typedef enum {
    HEALTHY,
    UNHEALTHY,
    DRAINING
} HealthStatus;

typedef enum {
    CIRCUIT_CLOSED,
    CIRCUIT_OPEN,
    CIRCUIT_HALF_OPEN
} CircuitState;

typedef struct Backend {
    char host[HTTP_HOST_SIZE];
    int port;

    HealthStatus health;
    CircuitState circuit;

    int active_connections;
    int max_connections;

    int consecutive_failures;
    int consecutive_successes;

    time_t next_health_check;  // current time + ACTIVE_HEALTH_CHECK_INTERVAL
    time_t circuit_reset_time; // If circuit is open when to check if can close again

    struct Backend *next;

} Backend;

Backend *add_backends_from_config(const char *file_name);
Backend *remove_backend(Backend *top, const char *hostname, int port) ;

#endif