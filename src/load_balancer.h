#ifndef LOAD_BALANCER_H
#define LOAD_BALANCER_H

#include <stdbool.h>

#include "backend_registry.h"

/**
 * @brief Checks whether a backend is configured to serve the given route.
 *
 * @param backend The backend to inspect.
 * @param route The incoming HTTP request route (query string ignored).
 *
 * @return true if the backend allows the route, false otherwise.
 */
bool backend_matches_route(const Backend *backend, const char *route);

/**
 * @brief Checks whether any backend in the registry is configured for the route.
 *
 * @param head The head of the backend registry.
 * @param route The incoming HTTP request route.
 *
 * @return true if at least one backend matches the route, false otherwise.
 */
bool has_matching_backend(Backend *head, const char *route);

/**
 * @brief Selects an available backend matching the route using round-robin scheduling.
 *
 * @param head The head of the backend registry.
 * @param route The incoming HTTP request route.
 *
 * @note Only healthy backends matching the route with closed (or half-open with test requests available)
 * circuits, not draining, and with available connection capacity are eligible.
 *
 * @return The selected backend, or NULL if none is available.
 */
Backend *select_backend(Backend *head, const char *route);

#endif