#include <stddef.h>
#include "load_balancer.h"
#include "health_check.h"

Backend *round_robin(Backend *head);

Backend *select_backend(Backend *head) {
    return round_robin(head);
}

/* Round-robin selection.
 */
static Backend *last_selected = NULL;

Backend *round_robin(Backend *head) {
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
        if (current->status != UNHEALTHY &&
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