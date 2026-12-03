#include <stddef.h>
#include "load_balancer.h"

/* Round-robin selection.
 * Implementation assisted by OpenAI ChatGPT.
 */

static Backend *last_selected = NULL;

Backend *select_backend(Backend *head)
{
    if (head == NULL)
    {
        return NULL;
    }

    Backend *start = head;

    if (last_selected != NULL)
    {
        start = last_selected->next;

        if (start == NULL)
        {
            start = head;
        }
    }

    Backend *current = start;

    do
    {
        if (current->health == HEALTHY &&
            current->circuit == CIRCUIT_CLOSED &&
            current->active_connections <
                current->max_connections)
        {

            last_selected = current;
            return current;
        }

        current = current->next;

        if (current == NULL)
        {
            current = head;
        }

    } while (current != start);

    return NULL;
}