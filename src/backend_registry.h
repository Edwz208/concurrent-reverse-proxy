#ifndef BACKEND_REG_H
#define BACKEND_REG_H

#include <time.h>
#include <stdbool.h>

#include "../src/http.h"

#define MAX_BACKEND_ROUTES 16

typedef enum {
    CIRCUIT_CLOSED,
    CIRCUIT_OPEN,
    CIRCUIT_HALF_OPEN
} CircuitState;

enum BackendStatus {
    HEALTHY,
    SLOW,
    UNHEALTHY,
    APPLICATION_FAILURE
};

typedef struct Backend {
    char host[HTTP_HOST_SIZE];
    int port;
    
    char routes[MAX_BACKEND_ROUTES][HTTP_ROUTE_SIZE];
    int num_routes;

    bool draining;
    CircuitState circuit;
    enum BackendStatus status;

    int passive_failures;
    int half_open_requests;
    int half_open_successes;

    int active_connections;
    int max_connections;

    int consecutive_health_failures;
    int consecutive_health_successes;

    long long circuit_reset_time; // Monotonic ms timestamp when OPEN circuit enters HALF_OPEN

    struct Backend *next;

} Backend;

/**
 * @brief Creates a linked list of struct Backend by reading from a file.
 * 
 * @param file_name The file to read from.
 * 
 * @return A pointer to the top of the struct Backend linked list, also the bottom-most within the file.
 * If there is an invalid field input, a missing required field, or an invalid file_name, return NULL.
 */
Backend *add_backends_from_config(const char *file_name);

/**
 * @brief Removes the first backend from the linked list with the given hostname and port.
 * 
 * @param top The address of the top of the struct Backend linked list.
 * @param hostname The hostname of the Backend.
 * @param port The port of the Backend.
 * 
 * @return The head of the new linked list. If a backend could not be found with that hostname and port,
 * return the head of the original linked list.
 */
Backend *remove_backend(Backend *top, const char *hostname, int port);

/**
 * Modifies in-place the value of an enum BackendStatus given a string.
 * 
 * @param str_status The string to convert to an integer within enum BackendStatus.
 * @param status The pointer to enum to alter.
 * 
 * @note Preconditions:
 * - str_status is a null-terminated char array.
 * 
 * @return 0 if successfully modified status, -1 if string does not match one of the status options (HEALTHY, UNHEALTHY, SLOW, APPLICATION_FAILURE).
 */
int strtohealth(const char *str_status, enum BackendStatus *status);

/**
 * Provides the enum-to-string mapping of BackendStatus.
 * 
 * @param status The enum value to convert.
 * 
 * @return A string of the enum value, i.e. HEALTHY -> "HEALTHY".
 */
const char *healthtostr(enum BackendStatus status);

/**
 * Free dynamically-allocated (malloc) backend struct.
 * 
 * @param top The head of the linked list of struct Backend.
 * 
 * @return 0 if successful, -1 if top is NULL.
 */
int free_backends(Backend *top);

#endif