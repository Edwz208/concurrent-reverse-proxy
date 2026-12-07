#ifndef PROXY_CONNECTION_H
#define PROXY_CONNECTION_H

#include <sys/select.h>
#include "backend_registry.h"

/**
 * @brief Adds active connection descriptors to the select sets.
 *
 * @param read_fds The set of descriptors monitored for reading.
 * @param write_fds The set of descriptors monitored for writing.
 * @param maxfd The highest descriptor already registered.
 *
 * @return The highest descriptor after registering connections.
 */
int proxy_prepare_fds(fd_set *read_fds, fd_set *write_fds, int maxfd);

/**
 * @brief Accepts and initializes a new client connection.
 *
 * @param listenfd The listening socket descriptor.
 *
 * @note Connections exceeding the client limit are closed.
 */
void proxy_accept_client(int listenfd);

/**
 * @brief Processes ready connections and expired deadlines.
 *
 * @param read_fds Descriptors ready for reading.
 * @param write_fds Descriptors ready for writing.
 * @param head The head of the backend registry.
 */
void proxy_process_connections(fd_set *read_fds, fd_set *write_fds, Backend *head);

/**
 * @brief Computes milliseconds until the earliest client deadline or retry timer.
 *
 * @return Milliseconds until the next timeout (>= 0), or -1 if no active client timers exist.
 */
long long proxy_next_timeout_ms(void);

/**
 * @brief Closes all active client and backend connections.
 */
void proxy_close_all(void);

#endif
