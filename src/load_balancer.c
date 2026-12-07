#include <stddef.h>
#include <string.h>
#include <stdbool.h>

#include "load_balancer.h"
#include "health_check.h"

static Backend *round_robin(Backend *head, const char *route);

bool backend_matches_route(const Backend *backend, const char *route) {
    if (backend == NULL || route == NULL) {
        return false;
    }

    size_t route_len = 0;
    while (route[route_len] != '\0' && route[route_len] != '?') {
        route_len++;
    }
    for (int i = 0; i < backend->num_routes; i++) {
        if (strlen(backend->routes[i]) == route_len &&
            strncmp(backend->routes[i], route, route_len) == 0) {
            return true;
        }
    }
    return false;
}

bool has_matching_backend(Backend *head, const char *route) {
    for (Backend *curr = head; curr != NULL; curr = curr->next) {
        if (backend_matches_route(curr, route)) {
            return true;
        }
    }
    return false;
}

Backend *select_backend(Backend *head, const char *route) {
    return round_robin(head, route);
}

/* Round-robin selection.
 */
static Backend *last_selected = NULL;

static Backend *round_robin(Backend *head, const char *route) {
    if (head == NULL) {
        return NULL;
    }

    Backend *start = head;

    if (last_selected != NULL) {
        start = last_selected->next;

        if (start == NULL) {
            start = head;
        }
    }

    Backend *current = start;

    do {
        if (backend_matches_route(current, route) &&
            current->status != UNHEALTHY &&
            current->active_connections < current->max_connections &&
            ((current->circuit == CIRCUIT_CLOSED && !current->draining) ||
             (current->circuit == CIRCUIT_HALF_OPEN &&
              current->half_open_requests < HALF_OPEN_MAX_REQUESTS))) {
            if (current->circuit == CIRCUIT_HALF_OPEN) {
                current->half_open_requests++;
            }
            last_selected = current;
            return current;
        }

        current = current->next;

        if (current == NULL) {
            current = head;
        }

    } while (current != start);

    return NULL;
}