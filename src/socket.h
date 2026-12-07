#ifndef SOCKET_H
#define SOCKET_H

#include <netinet/in.h> /* Internet domain header, for struct sockaddr_in */

#define MAX_HOSTNAME 256

/**
 * @brief Initialize a server IPv4 socket address associated with the given port.
 *
 * @param port The port on all local interfaces to listen on.
 *
 * @note Preconditions:
 * - 0 < port <= 65535
 *
 * @return Heap-allocated struct containing the details of the address or NULL if error.
 */
struct sockaddr_in *init_server_addr(int port);

/**
 * @brief Create and setup a socket for a server to listen on.
 *
 * @param self The struct containing the socket address.
 * @param num_queue The maximum number of pending connections the server can hold in its backlog
 *
 * @note Preconditions:
 * - num_queue >= 0
 *
 * @return The file descriptor socket is assigned to, accessible within this program or -1 on error.
 */
int set_up_server_socket(struct sockaddr_in *self, int num_queue);

/**
 * @brief Wait for and accept a new connection.
 *
 * @param listenfd The file descriptor to listen for new connections on.
 *
 * @return The new file descriptor for the client, -1 if the accept call failed.
 */
int accept_connection(int listenfd);

/**
 * @brief Create a socket and connect to the server indicated by the port and hostname.
 *
 * @param port The port for the server to connect to.
 * @param hostname The hostname of the server to connect to.
 *
 * @note Preconditions:
 * - The hostname resolves to an IPv4 address.
 * - 0 < port <= 65535.
 *
 * @return The connected socket descriptor soc or -1 on error.
 */
int connect_to_server(int port, const char *hostname);

/**
 * @brief Configures a socket to operate in non-blocking mode.
 *
 * @param fd The socket file descriptor.
 *
 * @note Preconditions:
 * - fd must be a valid, open file descriptor.
 *
 * @return 0 on success, or -1 if an error occurs.
 */
int set_nonblocking(int fd);

/**
 * @brief Makes a socket connection without blocking other code.
 * 
 * @param port The port for the server to connect to.
 * @param hostname The hostname of the server to connect to.
 * @param connected The value to modify in-place, 1 if connected successfully or 0 if still connecting.
 * 
 * @note Preconditions:
 * - The hostname resolves to an IPv4 address.
 * - 0 < port <= 65535.
 * 
 * @return The fd for the socket connection, or -1 if an error occured. Requires checking the socket i.e. with getsockopt() if it was still connecting
 * after returning. The fd will wake up a select() loop under write_fds when it becomes ready.
 */
int connect_nonblocking(int port, const char *hostname, int *connected);

#endif
