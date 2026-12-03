#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <errno.h>
#include <limits.h>
#include <string.h>
#include <stdbool.h>

#include "backend_registry.h"

#define MAX_LINE_SIZE 100
#define CONFIG_KEY_SIZE 64
#define CONFIG_VALUE_SIZE 128

static bool validate_num_input(const char *str);

Backend *add_backends_from_config(const char *file_name) {
    Backend *instance = NULL;
    Backend *top = NULL;

    char line[MAX_LINE_SIZE];
    char key[CONFIG_KEY_SIZE], value[CONFIG_VALUE_SIZE];

    FILE *fp = fopen(file_name, "r");
    if (fp == NULL) {
        perror("fopen");
        return NULL;
    }

    while (fgets(line, sizeof(line), fp) != NULL) {
        // Skip empty lines and comments starting with '#'
        if (line[0] == '\n' || line[0] == '#') {
            if (instance != NULL) {
                instance->next = top;
                printf("backend created: %s:%d max_conn: %d\n", instance->host, instance->port, instance->max_connections);
                top = instance;
                instance = NULL;
            }

            continue;
        }

        if (sscanf(line, "%63[^=]=%127s", key, value) == 2) {
            if (instance == NULL) {
                instance = malloc(sizeof(Backend));
                if (instance == NULL) {
                    perror("malloc");
                    fclose(fp);
                    return NULL;
                } 
                instance->active_connections = 0;
                instance->consecutive_failures = 0;
                instance->consecutive_successes = 0;
                instance->health = HEALTHY;
                instance->circuit = CIRCUIT_CLOSED;
                instance->next_health_check = time(NULL) + ACTIVE_HEALTH_CHECK_INTERVAL;
                instance->circuit_reset_time = time(NULL);
            }
            if (strcmp(key, "host") == 0) {
                if (value[0] == '\0') {
                    fprintf(stderr, "%s: invalid host\n", key);
                    free(instance);
                    fclose(fp);
                    return NULL;
                }
                strncpy(instance->host, value, sizeof(instance->host) - 1);
                instance->host[sizeof(instance->host) - 1] = '\0';
            } else if (strcmp(key, "port") == 0) {
                int port = (int)strtol(value, NULL, 10);
                if (validate_num_input(value) && port > 0 && port <= 65535) {
                    instance->port = port;
                }
                else {
                    fprintf(stderr, "%s: invalid input port\n", key);
                    free(instance);
                    fclose(fp);
                    return NULL;
                }
            } else if (strcmp(key, "max_connections") == 0) {
                int max_conn = (int)strtol(value, NULL, 10);
                if (validate_num_input(value) && max_conn > 0) {
                    instance->max_connections = max_conn;
                }
                else {
                    fprintf(stderr, "%s: invalid input max_connections\n", key);
                    free(instance);
                    fclose(fp);
                    return NULL;
                }
            }
        }
    }
    if (instance != NULL) {
        instance->next = top;
        top = instance;
    }
    fclose(fp);
    return top;
}

Backend *remove_backend(Backend *top, const char *hostname, int port) {
    Backend **p;

    if (top == NULL) {
        return NULL;
    }
    if (hostname == NULL) {
        return top;
    }

    if (port <= 0 || port > 65535) {
        return top;
    }

    for (p = &top; *p && (strcmp((*p)->host, hostname) != 0 || (*p)->port != port); p = &(*p)->next)
        ;
    // Now, p points to (1) top, or (2) a pointer to another backend
    // This avoids a special case for removing the head of the list
    if (*p) {
        Backend *t = (*p)->next;
        printf("Removing backend %s:%d\n", (*p)->host, (*p)->port);
        free(*p);
        *p = t;
    } else {
        fprintf(stderr, "Trying to remove backend %s:%d, but I don't know about it\n",
                 hostname, port);
    }
    return top;
}

static bool validate_num_input(const char *str) {
    if (str == NULL) {
        return false;
    }
    char *endptr = NULL;
    errno = 0;
    long val = strtol(str, &endptr, 10);

    // No digits were found at all or extra non-numeric characters after number
    if (endptr == str || *endptr != '\0') {
        return false;
    }

    // Number is out of range for a int
    if (errno == ERANGE || val >= INT_MAX || val <= INT_MIN) {
        return false;
    }
    return true;
}