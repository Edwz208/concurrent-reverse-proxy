#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <errno.h>
#include <signal.h>
#include <sys/select.h>

#include "socket.h"
#include "backend_registry.h"
#include "proxy_connection.h"
#include "constants.h"
#include "health_check.h"

#define BACKLOG 32
#define DEFAULT_SELECT_TIMEOUT_MS 5000 // Needed in case that nothing ever needs a timeout so as to not infinite loop on a single select()

static struct timeval compute_select_timeout(Backend *head, HealthProbe *probes) {
    long long min_ms = DEFAULT_SELECT_TIMEOUT_MS;
    time_t now = time(NULL);

    long long proxy_ms = proxy_next_timeout_ms();
    if (proxy_ms >= 0 && proxy_ms < min_ms) {
        min_ms = proxy_ms;
    }

    time_t next_health = health_check_next_timeout(probes);
    if (next_health >= 0) {
        long long rem_ms = (long long)(next_health - now) * 1000LL;
        if (rem_ms < 0) {
            rem_ms = 0;
        }
        if (rem_ms < min_ms) {
            min_ms = rem_ms;
        }
    }

    time_t next_circuit = circuit_next_timeout(head);
    if (next_circuit >= 0) {
        long long rem_ms = (long long)(next_circuit - now) * 1000LL;
        if (rem_ms < 0) {
            rem_ms = 0;
        }
        if (rem_ms < min_ms) {
            min_ms = rem_ms;
        }
    }

    struct timeval tv;
    tv.tv_sec = min_ms / 1000;
    tv.tv_usec = (min_ms % 1000) * 1000;
    return tv;
}

int main(void) {
    signal(SIGPIPE, SIG_IGN);   // Needed as to not crash when a send() sends to closed socket, return -1 instead.
    srand((unsigned int)time(NULL));    // Seeds rand() with timestamp to truely randomize the sequence of jitter delays

    Backend *head = add_backends_from_config("config/backends.conf");

    if (head == NULL) {
        fprintf(stderr, "No backends available\n");
        return 1;
    }
    HealthProbe *probes = create_health_probes(head);
    if (probes == NULL) { 
        free_backends(head);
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

        update_circuits(head);
        health_check_add_fds(probes, &read_fds, &write_fds, &maxfd);
        struct timeval timeout = compute_select_timeout(head, probes);
        int ready = select(maxfd + 1, &read_fds, &write_fds, NULL, &timeout);

        if (ready < 0) {
            if (errno == EINTR) {
                // Safely ignore system call interuptions
                continue;
            }
            // Otherwise real error
            perror("select");
            break;
        }

        // New client has been found
        if (FD_ISSET(listenfd, &read_fds)) {
            proxy_accept_client(listenfd);
        }
        health_check_handle_fds(probes, &read_fds, &write_fds);
        proxy_process_connections(&read_fds, &write_fds, head);
    }

    proxy_close_all();
    close(listenfd);

    return 0;
}
