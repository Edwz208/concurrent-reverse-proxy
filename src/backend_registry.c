#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>

#include "backend_registry.h"
#include "validation_helpers.h"

#define MAX_LINE_SIZE 100
#define CONFIG_KEY_SIZE 64
#define CONFIG_VALUE_SIZE 128

int free_backends(Backend *top);


/* Used to add routes from a list in the configuration file to a struct Backend array of routes.
 * Routes are split using commas, no space in between.
*/
static void parse_routes_list(Backend *instance, const char *value) {
    if (instance == NULL || value == NULL) {
        return;
    }

    char copy[CONFIG_VALUE_SIZE];
    strncpy(copy, value, sizeof(copy) - 1);
    copy[sizeof(copy) - 1] = '\0';

    char *tok = strtok(copy, ",");
    while (tok != NULL && instance->num_routes < MAX_BACKEND_ROUTES) {
        // Add the route into the Backend route array
        strncpy(instance->routes[instance->num_routes], tok, HTTP_ROUTE_SIZE - 1);
        instance->routes[instance->num_routes][HTTP_ROUTE_SIZE - 1] = '\0';
        instance->num_routes++;
        tok = strtok(NULL, ",");    // NULL is passed because strtok() continues parsing the same string
    }
}

/* Makes sure that every backend has a route by inserting "/" when there isn't one.
 */ 
static void ensure_default_route(Backend *instance) {
    if (instance->num_routes == 0) {
        strncpy(instance->routes[0], "/", HTTP_ROUTE_SIZE - 1);
        instance->routes[0][HTTP_ROUTE_SIZE - 1] = '\0';
        instance->num_routes = 1;
    }
}

/* Free up the memory dynamically allocated for all the backends and close the fp fd.
 * Whenver a pointer is NULL assume that it means don't have to deal with its lifespan handling.
*/
void lifespan_handler(Backend *top, Backend *b, FILE *fp, const char *entry_key) {
    if (entry_key != NULL) {
        fprintf(stderr, "Error: invalid backend %s\n", entry_key);
    }
    if (b != NULL) {
        free(b);
    }
    if (top != NULL) {
        free_backends(top);
    }
    if (fp != NULL) {
        fclose(fp);
    }
}

/* Sets the starting values for each of the fields within the struct Backend instance.
*/
void initialize_backend(Backend *instance) {

    if (instance == NULL) {
        return;
    }

    instance->host[0] = '\0';
    instance->port = -1;
    instance->num_routes = 0;
    instance->max_connections = -1;
    instance->active_connections = 0;
    instance->consecutive_health_failures = 0;
    instance->consecutive_health_successes = 0;
    instance->passive_failures = 0;
    instance->half_open_requests = 0;
    instance->half_open_successes = 0;
    instance->draining = false;
    instance->status = HEALTHY;
    instance->circuit = CIRCUIT_CLOSED;
    instance->circuit_reset_time = 0;
}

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

    // Read until EOF or read error occurs
    while (fgets(line, sizeof(line), fp) != NULL) {

        // Skip empty lines and comments starting with '#'
        if (line[0] == '\n' || line[0] == '#') {
            // Empty lines could mean BOF or end of a Backend
            if (instance != NULL) {
                // We don't check status, assume HEALTHY and it can change itself later
                // We don't check route, assume that every backend can handle the default route "/"
                if (instance->host[0] == '\0' || instance->port == -1 || instance->max_connections == -1) {
                    lifespan_handler(top, instance, fp, "missing required field");
                    return NULL;
                }
                ensure_default_route(instance);
                instance->next = top;
                top = instance;
                instance = NULL;
            }

            continue;
        }

        if (sscanf(line, "%63[^=]=%127s", key, value) == 2) {
            // If instance isn't declared at the BOF or after an empty line
            if (instance == NULL) {
                instance = malloc(sizeof(Backend));
                if (instance == NULL) {
                    perror("malloc");
                    lifespan_handler(top, NULL, fp, NULL);
                    return NULL;
                } 
                initialize_backend(instance);
            }
            if (strcmp(key, "host") == 0) {
                if (value[0] == '\0') {
                    lifespan_handler(top, instance, fp, "host");
                    return NULL;
                }
                strncpy(instance->host, value, sizeof(instance->host) - 1);
                instance->host[sizeof(instance->host) - 1] = '\0';
            } else if (strcmp(key, "port") == 0) {
                int port = (int)strtol(value, NULL, 10);
                if (validate_num_input(value, 0, 65535)) {
                    instance->port = port;
                }
                else {
                    lifespan_handler(top, instance, fp, "port");
                    return NULL;
                }
            } else if (strcmp(key, "status") == 0) {
                if (strtohealth(value, &(instance->status)) == -1) {
                    lifespan_handler(top, instance, fp, "status");
                    return NULL;
                }
            } else if (strcmp(key, "routes") == 0) {
                parse_routes_list(instance, value);
            } else if (strcmp(key, "max_connections") == 0) {
                int max_conn = (int)strtol(value, NULL, 10);
                if (validate_num_input(value, 0, INT_MAX)) {
                    instance->max_connections = max_conn;
                }
                else {
                    lifespan_handler(top, instance, fp, "max_connections");
                    return NULL;
                }
            }
        }
    }
    // EOF or read error, either way check if current instance is good
    if (instance != NULL) {
        if (instance->host[0] == '\0' || instance->port == -1 || instance->max_connections == -1) {
            lifespan_handler(top, instance, fp, "missing required field");
            return NULL;
        }
        ensure_default_route(instance);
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

int strtohealth(const char *str_status, enum BackendStatus *status) {
    if (strcmp(str_status, "HEALTHY") == 0) {
        *status = HEALTHY;
    }
    else if (strcmp(str_status, "SLOW") == 0) {
        *status = SLOW;
    }
    
    else if (strcmp(str_status, "UNHEALTHY") == 0) {
        *status = UNHEALTHY;
    }

    else if (strcmp(str_status, "APPLICATION_FAILURE") == 0){
        *status = APPLICATION_FAILURE;
    }
    else {
        return -1;
    }
    return 0;
}


const char *healthtostr(enum BackendStatus status) {
    if (status == 0) {
        return "HEALTHY";
    }
    else if (status == 1) {
        return "SLOW";
    }
    else if (status == 2) {
        return "UNHEALTHY";
    }
    else if (status == 3) {
        return "APPLICATION_FAILURE";
    }
    return NULL;
}

int free_backends(Backend *top) {
    if (top == NULL) {
        return -1;
    }
    Backend *next = top->next;
    while (next != NULL) {
        free(top);
        top = next;
        next = next->next;
    }
    free(top);
    return 0;
}