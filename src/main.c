#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <errno.h>
#include <signal.h>
#include <sys/select.h>

#include "socket.h"
#include "backend_registry.h"
#include "proxy_connection.h"

#define PROXY_PORT 8080
#define BACKLOG 32

int main(void) {
    signal(SIGPIPE, SIG_IGN);

    Backend *head = add_backends_from_config("config/backends.conf");

    if (head == NULL) {
        fprintf(stderr, "No backends available\n");
        return 1;
    }

    struct sockaddr_in *addr = init_server_addr(PROXY_PORT);

    if (addr == NULL) {
        return 1;
    }

    int listenfd = set_up_server_socket(addr, BACKLOG);
    free(addr);

    if (listenfd < 0) {
        return 1;
    }

    if (listenfd >= FD_SETSIZE || set_nonblocking(listenfd) < 0) {
        close(listenfd);
        return 1;
    }

    printf("Reverse proxy listening on port %d\n", PROXY_PORT);

    while (1) {
        fd_set read_fds;
        fd_set write_fds;

        FD_ZERO(&read_fds);
        FD_ZERO(&write_fds);
        FD_SET(listenfd, &read_fds);

        int maxfd = proxy_prepare_fds(&read_fds, &write_fds, listenfd);

        struct timeval timeout = {1, 0};

        int ready = select(maxfd + 1, &read_fds, &write_fds, NULL, &timeout);

        if (ready < 0) {
            if (errno == EINTR) {
                continue;
            }

            perror("select");
            break;
        }

        if (FD_ISSET(listenfd, &read_fds)) {
            proxy_accept_client(listenfd);
        }

        proxy_process_connections(&read_fds, &write_fds, head);
    }

    proxy_close_all();
    close(listenfd);

    return 0;
}
