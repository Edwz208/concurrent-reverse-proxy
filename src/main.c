#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <sys/select.h>
#include <errno.h>
#include <sys/socket.h>
#include <signal.h>
#include <sys/time.h>

#include "socket.h"
#include "http.h"
#include "backend_registry.h"
#include "load_balancer.h"

#define PROXY_PORT 8080
#define BACKLOG 32
#define BUFFER_SIZE 8192

/* Implementation assisted by OpenAI ChatGPT. */

typedef struct
{
    char buffer[BUFFER_SIZE];
    int inbuf;
} Client;

static Client clients[FD_SETSIZE];
static int send_all(int fd, const char *buf, size_t len)
{
    size_t sent = 0;

    while (sent < len)
    {
        ssize_t n = write(fd, buf + sent, len - sent);

        if (n < 0 && errno == EINTR)
        {
            continue;
        }

        if (n <= 0)
        {
            return -1;
        }

        sent += n;
    }

    return 0;
}

static void forward_request(int clientfd,
                            Backend *backend,
                            const char *request,
                            int request_len)
{
    int backendfd = connect_to_server(
        backend->port, backend->host);

    if (backendfd < 0)
    {
        const char *response =
            "HTTP/1.1 503 Service Unavailable\r\n"
            "Content-Length: 0\r\n"
            "Connection: close\r\n\r\n";

        send_all(clientfd, response, strlen(response));
        return;
    }

    struct timeval timeout = {5, 0};

    setsockopt(backendfd, SOL_SOCKET, SO_RCVTIMEO,
               &timeout, sizeof(timeout));

    setsockopt(backendfd, SOL_SOCKET, SO_SNDTIMEO,
               &timeout, sizeof(timeout));

    setsockopt(clientfd, SOL_SOCKET, SO_SNDTIMEO,
               &timeout, sizeof(timeout));

    backend->active_connections++;

    if (send_all(backendfd, request, request_len) == 0)
    {
        char buffer[8192];
        ssize_t n;

        while ((n = read(backendfd, buffer,
                         sizeof(buffer))) != 0)
        {
            if (n < 0)
            {
                if (errno == EINTR)
                {
                    continue;
                }

                break;
            }

            if (send_all(clientfd, buffer, n) < 0)
            {
                break;
            }
        }
    }

    backend->active_connections--;

    close(backendfd);
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    Backend *head = add_backends_from_config(
        "config/backends.conf");

    if (head == NULL)
    {
        fprintf(stderr, "No backends available\n");
        return 1;
    }

    struct sockaddr_in *addr =
        init_server_addr(PROXY_PORT);

    if (addr == NULL)
    {
        return 1;
    }

    int listenfd = set_up_server_socket(addr, BACKLOG);

    free(addr);

    if (listenfd < 0)
    {
        return 1;
    }

    if (listenfd >= FD_SETSIZE)
    {
        close(listenfd);
        return 1;
    }

    printf("Reverse proxy listening on port %d\n",
           PROXY_PORT);

    fd_set all_fds;
    fd_set read_fds;

    FD_ZERO(&all_fds);
    FD_SET(listenfd, &all_fds);

    int maxfd = listenfd;

    while (1)
    {
        read_fds = all_fds;

        int ready = select(maxfd + 1, &read_fds,
                           NULL, NULL, NULL);

        if (ready < 0)
        {
            if (errno == EINTR)
            {
                continue;
            }

            perror("select");
            break;
        }

        // Accept new clients
        if (FD_ISSET(listenfd, &read_fds))
        {
            int clientfd = accept_connection(listenfd);

            if (clientfd >= 0)
            {
                if (clientfd >= FD_SETSIZE)
                {
                    close(clientfd);
                }
                else
                {
                    clients[clientfd].inbuf = 0;

                    FD_SET(clientfd, &all_fds);

                    if (clientfd > maxfd)
                    {
                        maxfd = clientfd;
                    }

                    printf("Client connected: fd = %d\n",
                           clientfd);
                }
            }
        }

        // Handle existing clients
        for (int fd = 0; fd <= maxfd; fd++)
        {
            if (fd == listenfd ||
                !FD_ISSET(fd, &read_fds))
            {
                continue;
            }

            Client *client = &clients[fd];

            int room = BUFFER_SIZE - client->inbuf - 1;

            if (room <= 0)
            {
                fprintf(stderr, "Request too large\n");

                close(fd);
                FD_CLR(fd, &all_fds);
                client->inbuf = 0;
                continue;
            }

            ssize_t n = read(
                fd,
                client->buffer + client->inbuf,
                room);

            if (n < 0 && errno == EINTR)
            {
                continue;
            }

            if (n <= 0)
            {
                printf("Client disconnected: fd = %d\n",
                       fd);

                close(fd);
                FD_CLR(fd, &all_fds);
                client->inbuf = 0;
                continue;
            }

            client->inbuf += n;
            client->buffer[client->inbuf] = '\0';

            int header_end = find_header_end(
                client->buffer,
                client->inbuf);

            if (header_end < 0)
            {
                continue;
            }

            HttpRequest request;
            
            if (parse_request_line(client->buffer, &request) < 0)
            {
                fprintf(stderr, "Invalid HTTP request\n");

                close(fd);
                FD_CLR(fd, &all_fds);
                client->inbuf = 0;

                continue;
            }

            Backend *backend = select_backend(head);

            if (backend != NULL)
            {
                printf("Selected backend: %s:%d\n",
                       backend->host,
                       backend->port);

                forward_request(fd, backend,
                                client->buffer,
                                header_end);
            }
            else
            {
                printf("No available backend\n");

                const char *response =
                    "HTTP/1.1 503 Service Unavailable\r\n"
                    "Content-Length: 0\r\n"
                    "Connection: close\r\n\r\n";

                send_all(fd, response, strlen(response));
            }

            close(fd);
            FD_CLR(fd, &all_fds);
            client->inbuf = 0;
        }
    }

    close(listenfd);

    return 0;
}