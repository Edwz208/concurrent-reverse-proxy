#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h> /* inet_ntoa */
#include <netdb.h>     /* gethostname */
#include <sys/socket.h>
#include <fcntl.h>
#include <errno.h>

#include "socket.h"

// Builds on top of starter code select-demo provided in class
struct sockaddr_in *init_server_addr(int port) {
    if (port <= 0 || port > 65535) {
        return NULL;
    }

    struct sockaddr_in *addr = malloc(sizeof(struct sockaddr_in));
    if (addr == NULL) {
        perror("malloc");
        return NULL;
    }

    // Set socket to IPv4 addresses.
    addr->sin_family = AF_INET;

    // The port the process will listen on.
    addr->sin_port = htons(port);

    // Clear this field; sin_zero is used for padding for the struct.
    memset(&(addr->sin_zero), 0, 8);

    // Listen on all network interfaces.
    addr->sin_addr.s_addr = INADDR_ANY;

    return addr;
}

int set_up_server_socket(struct sockaddr_in *self, int num_queue) {
    if (self == NULL || num_queue < 0) {
        return -1;
    }
    int soc = socket(AF_INET, SOCK_STREAM, 0);
    if (soc < 0) {
        perror("socket");
        return -1;
    }

    // Make sure we can reuse the port immediately after the
    // server terminates. Avoids the "address in use" error
    int on = 1;
    int status = setsockopt(soc, SOL_SOCKET, SO_REUSEADDR, (const char *)&on, sizeof(on));
    if (status < 0) {
        perror("setsockopt");
        close(soc);
        return -1;
    }

    // Associate the process with the address and a port
    if (bind(soc, (struct sockaddr *)self, sizeof(*self)) < 0) {
        // bind failed; could be because port is in use.
        perror("bind");
        close(soc);
        return -1;
    }

    // Set up a queue in the kernel to hold pending connections.
    if (listen(soc, num_queue) < 0) {
        // listen failed
        perror("listen");
        close(soc);
        return -1;
    }

    return soc;
}

int accept_connection(int listenfd) {
    if (listenfd < 0) {
        return -1;
    }
    struct sockaddr_in peer;
    unsigned int peer_len = sizeof(peer);
    peer.sin_family = AF_INET;

    fprintf(stderr, "Waiting for a new connection...\n");
    int client_socket = accept(listenfd, (struct sockaddr *)&peer, &peer_len);
    if (client_socket < 0) {
        perror("accept");
        return -1;
    } else {
        fprintf(stderr, "New connection accepted\n");
        /*"New connection accepted from %s:%d\n",
        inet_ntoa(peer.sin_addr),
        ntohs(peer.sin_port));
        */
        return client_socket;
    }
}

/******************************************************************************
 * Client-specific functions
 *****************************************************************************/

int connect_to_server(int port, const char *hostname) {
    if (hostname == NULL) {
        return -1;
    }
    if (port <= 0 || port > 65535) {
        return -1;
    }
    int soc = socket(AF_INET, SOCK_STREAM, 0);
    if (soc < 0) {
        perror("socket");
        return -1;
    }
    struct sockaddr_in addr;

    // Allow sockets across machines.
    addr.sin_family = AF_INET;
    // The port the server will be listening on.
    addr.sin_port = htons(port);
    // Clear this field; sin_zero is used for padding for the struct.
    memset(&(addr.sin_zero), 0, 8);

    // Lookup host IP address.
    struct hostent *hp = gethostbyname(hostname);
    if (hp == NULL) {
        fprintf(stderr, "unknown host %s\n", hostname);
        close(soc);
        return -1;
    }

    addr.sin_addr = *((struct in_addr *)hp->h_addr);

    // Request connection to server.
    if (connect(soc, (struct sockaddr *)&addr, sizeof(addr)) == -1) {
        perror("connect");
        close(soc);
        return -1;
    }

    return soc;
}

int set_nonblocking(int fd) {
    // Use of fcntl to manipulate an existing open socket assisted by ChatGPT.
    int flags = fcntl(fd, F_GETFL, 0);

    if (flags < 0) {
        return -1;
    }

    return fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

int connect_nonblocking(int port, const char *hostname, int *connected) {
    // SOCK_NONBLOCK as a solution to create nonblocking sockets found with Gemini.
    int fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
    if (fd < 0) {
        return -1;
    }

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (inet_pton(AF_INET, hostname, &addr.sin_addr) != 1) {
        close(fd);
        return -1;
    }

    int res = connect(fd, (struct sockaddr *)&addr, sizeof(addr));
    if (res == 0) {
        *connected = 1;       // Connected right away
        return fd;
    }
    if (errno == EINPROGRESS) {
        *connected = 0;       // Handshake in flight
        return fd;
    }

    // Another error
    close(fd);
    return -1;
}
