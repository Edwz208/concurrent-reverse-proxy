#ifndef LOAD_BALANCER_H
#define LOAD_BALANCER_H

#include "backend_registry.h"

/**
 * @brief Selects an available backend using round-robin scheduling.
 *
 * @param head The head of the backend registry.
 *
 * @note Only healthy backends with closed circuits and available
 * connection capacity are eligible.
 *
 * @return The selected backend, or NULL if none is available.
 */
Backend *select_backend(Backend *head);

#endif