#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <errno.h>
#include <limits.h>

#include "backend_registry.h"

#define ACTIVE_HEALTH_CHECK_INTERVAL 5 // seconds
#define CIRCUIT_RESET_TIME 10 // seconds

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

typedef struct {
    char host[256];
    int port;

    HealthStatus health;
    CircuitState circuit;

    int active_connections;
    int max_connections;

    int consecutive_failures;
    int consecutive_successes;

    long long next_health_check;  // current time + ACTIVE_HEALTH_CHECK_INTERVAL
    long long circuit_reset_time; // If circuit is open when to check if can close again

    Backend *next;

} Backend;


void mark_unhealthy() {
    
}

static Backend *add_backend(struct Backend *top, FILE *next_backend) {
    if (next_backend == NULL || top == NULL) {
        return 1;
    }

    Backend *instance = malloc(sizeof(Backend));
    if (!instance) {
        perror("malloc");
        exit(1);
    }
    instance->active_connections = 0;
    instance->consecutive_failures = 0;
    instance->consecutive_successes = 0;
    instance->health = HEALTHY;
    instance->circuit = CIRCUIT_CLOSED;
    instance->next_health_check = time(NULL) + ACTIVE_HEALTH_CHECK_INTERVAL;
    instance->circuit_reset_time = CIRCUIT_RESET_TIME;

    printf("Adding backend %s\n");
    char line;
    char key, value;

    while (fgets(line, sizeof(line), next_backend) != NULL) {
        // Skip empty lines and comments starting with '#'
        if (line == '\n' || line == '\r' || line == '#') {
            continue;
        }

        if (sscanf(line, "%63[^=]=%127s", key, value) == 2) {
            
            if (strcmp(key, "host") == 0) {
                strncpy(instance->host, value, sizeof(instance->host) - 1);
                instance->host[sizeof(instance->host) - 1] = '\0';
            } else if (strcmp(key, "port") == 0) {
                if (validate_num_input(value)) {
                    instance->port = (int)strol(value, NULL, NULL);
                }
                else {
                    fprintf(stderr, "%s: invalid input port\n", key);
                    return 1;
                }
            } else if (strcmp(key, "max_connections") == 0) {
                if (validate_num_input(value)) {
                    instance->max_connections = (int)strol(value, NULL, NULL);
                }
                else {
                    fprintf(stderr, "%s: invalid input max_connections\n", key);
                    return 1;
                }
            }
        }
    }
    instance->next = top;
    top = instance;
    return top;
}

static struct client *removeclient(struct client *top, int fd) {
    struct client **p;

    for (p = &top; *p && (*p)->fd != fd; p = &(*p)->next)
        ;
    // Now, p points to (1) top, or (2) a pointer to another client
    // This avoids a special case for removing the head of the list
    if (*p) {
        struct client *t = (*p)->next;
        printf("Removing client %d %s\n", fd, inet_ntoa((*p)->ipaddr));
        free(*p);
        *p = t;
    } else {
        fprintf(stderr, "Trying to remove fd %d, but I don't know about it\n",
                 fd);
    }
    return top;
}

static bool validate_num_input(const char *str) {
    char *endptr = NULL;
    errno = 0;
    long val = strtol(str, &endptr, 10);

    // 1. No digits were found at all
    if (endptr == str) {
        return false;
    }

    // 2. Number is out of range for a int
    if (errno == ERANGE && (val == INT_MAX || val == INT_MIN)) {
        return false;
    }

    // 3. Extra non-numeric characters exist after the number
    if (*endptr != '\0') {
        return false;
    }
    return true;
}