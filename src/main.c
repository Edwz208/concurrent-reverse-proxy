#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <time.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/select.h>

#include "socket.h"
#include "http.h"
#include "backend_registry.h"
#include "load_balancer.h"

#define PROXY_PORT 8080
#define BACKLOG 32
#define BUFFER_SIZE 8192
#define REQUEST_TIMEOUT 10
#define MAX_CLIENTS 128

/* Implementation assisted by OpenAI ChatGPT. */

typedef enum
{
    UNUSED,
    READING_REQUEST,
    CONNECTING_BACKEND,
    SENDING_REQUEST,
    READING_RESPONSE,
    SENDING_RESPONSE
} ClientState;

typedef struct
{
    ClientState state;

    int backendfd;
    Backend *backend;

    char request[BUFFER_SIZE];
    int request_len;
    int request_sent;

    char response[BUFFER_SIZE];
    int response_len;
    int response_sent;

    int response_started;

    time_t deadline;
} Client;

static Client clients[FD_SETSIZE];
static int active_clients = 0;

static int set_nonblocking(int fd)
{
    int flags = fcntl(fd, F_GETFL, 0);

    if (flags < 0)
        return -1;

    return fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

static void close_backend(Client *client)
{
    if (client->backendfd >= 0)
    {
        close(client->backendfd);
        client->backendfd = -1;
    }

    if (client->backend != NULL)
    {
        client->backend->active_connections--;
        client->backend = NULL;
    }
}

static void close_client(int fd)
{
    Client *client = &clients[fd];

    close_backend(client);
    close(fd);

    memset(client, 0, sizeof(*client));

    client->state = UNUSED;
    client->backendfd = -1;

    active_clients--;
}

static void error_response(int fd, int code,
                           const char *reason)
{
    Client *client = &clients[fd];

    close_backend(client);

    if (client->response_started)
    {
        close_client(fd);
        return;
    }

    client->response_len = snprintf(
        client->response,
        sizeof(client->response),
        "HTTP/1.1 %d %s\r\n"
        "Content-Length: 0\r\n"
        "Connection: close\r\n\r\n",
        code, reason);

    client->response_sent = 0;
    client->state = SENDING_RESPONSE;
    client->deadline = time(NULL) + REQUEST_TIMEOUT;
}

static void start_backend(int fd, Backend *backend)
{
    Client *client = &clients[fd];

    int soc = socket(AF_INET, SOCK_STREAM, 0);

    if (soc < 0)
    {
        error_response(fd, 503, "Service Unavailable");
        return;
    }

    if (soc >= FD_SETSIZE ||
        set_nonblocking(soc) < 0)
    {
        close(soc);
        error_response(fd, 503, "Service Unavailable");
        return;
    }

    struct sockaddr_in addr;

    memset(&addr, 0, sizeof(addr));

    addr.sin_family = AF_INET;
    addr.sin_port = htons(backend->port);

    if (inet_pton(AF_INET, backend->host,
                  &addr.sin_addr) != 1)
    {
        close(soc);
        error_response(fd, 503, "Service Unavailable");
        return;
    }

    int result = connect(
        soc,
        (struct sockaddr *)&addr,
        sizeof(addr));

    if (result < 0 && errno != EINPROGRESS)
    {
        close(soc);
        error_response(fd, 503, "Service Unavailable");
        return;
    }

    client->backendfd = soc;
    client->backend = backend;

    backend->active_connections++;

    if (result == 0)
        client->state = SENDING_REQUEST;
    else
        client->state = CONNECTING_BACKEND;

    printf("Selected backend: %s:%d, active=%d\n",
           backend->host,
           backend->port,
           backend->active_connections);
}

static void read_request(int fd, Backend *head)
{
    Client *client = &clients[fd];

    int room = BUFFER_SIZE - client->request_len - 1;

    if (room <= 0)
    {
        error_response(fd, 413, "Content Too Large");
        return;
    }

    ssize_t n = read(
        fd,
        client->request + client->request_len,
        room);

    if (n < 0)
    {
        if (errno == EAGAIN ||
            errno == EWOULDBLOCK ||
            errno == EINTR)
            return;

        close_client(fd);
        return;
    }

    if (n == 0)
    {
        close_client(fd);
        return;
    }

    client->request_len += n;
    client->request[client->request_len] = '\0';

    int header_end = find_header_end(
        client->request,
        client->request_len);

    if (header_end < 0)
        return;

    HttpRequest request;

    if (parse_request_line(
            client->request, &request) < 0)
    {
        error_response(fd, 400, "Bad Request");
        return;
    }

    char *length = parse_header(
        client->request, "Content-Length:", 15);

    long body_len = 0;

    if (length != NULL)
    {
        char *end;
        errno = 0;

        body_len = strtol(length, &end, 10);

        int invalid = errno == ERANGE ||
                      end == length ||
                      *end != '\0' ||
                      body_len < 0;

        free(length);

        if (invalid)
        {
            error_response(fd, 400, "Bad Request");
            return;
        }
    }

    if (body_len > BUFFER_SIZE - header_end - 1)
    {
        error_response(fd, 413, "Content Too Large");
        return;
    }

    int total = header_end + (int)body_len;

    if (client->request_len < total)
        return;

    client->request_len = total;

    printf("Client %d: %s %s\n",
           fd, request.method, request.route);

    Backend *backend = select_backend(head);

    if (backend == NULL)
    {
        error_response(fd, 503, "Service Unavailable");
        return;
    }

    start_backend(fd, backend);
}

static void finish_connect(int fd)
{
    Client *client = &clients[fd];

    int error = 0;
    socklen_t len = sizeof(error);

    if (getsockopt(client->backendfd,
                   SOL_SOCKET, SO_ERROR,
                   &error, &len) < 0 ||
        error != 0)
    {
        error_response(fd, 503, "Service Unavailable");
        return;
    }

    client->state = SENDING_REQUEST;
}

static void send_request(int fd)
{
    Client *client = &clients[fd];

    ssize_t n = write(
        client->backendfd,
        client->request + client->request_sent,
        client->request_len - client->request_sent);

    if (n < 0)
    {
        if (errno == EAGAIN ||
            errno == EWOULDBLOCK ||
            errno == EINTR)
            return;

        error_response(fd, 502, "Bad Gateway");
        return;
    }

    if (n == 0)
    {
        fprintf(stderr, "Backend write returned zero\n");
        error_response(fd, 502, "Bad Gateway");
        return;
    }

    client->request_sent += n;

    if (client->request_sent == client->request_len)
        client->state = READING_RESPONSE;
}

static void read_response(int fd)
{
    Client *client = &clients[fd];

    ssize_t n = read(
        client->backendfd,
        client->response,
        sizeof(client->response));

    if (n < 0)
    {
        if (errno == EAGAIN ||
            errno == EWOULDBLOCK ||
            errno == EINTR)
            return;

        perror("Backend read failed");

        error_response(fd, 502, "Bad Gateway");
        return;
    }

    if (n == 0)
    {
        if (!client->response_started)
        {
            fprintf(stderr,
                    "Backend %s:%d closed before responding\n",
                    client->backend->host,
                    client->backend->port);

            error_response(fd, 502, "Bad Gateway");
        }
        else
        {
            close_client(fd);
        }

        return;
    }

    client->response_len = n;
    client->response_sent = 0;
    client->state = SENDING_RESPONSE;
}

static void send_response(int fd)
{
    Client *client = &clients[fd];

    ssize_t n = write(
        fd,
        client->response + client->response_sent,
        client->response_len - client->response_sent);

    if (n < 0)
    {
        if (errno == EAGAIN ||
            errno == EWOULDBLOCK ||
            errno == EINTR)
            return;

        close_client(fd);
        return;
    }

    if (n == 0)
    {
        close_client(fd);
        return;
    }

    client->response_started = 1;
    client->response_sent += n;

    if (client->response_sent == client->response_len)
    {
        if (client->backendfd < 0)
            close_client(fd);
        else
            client->state = READING_RESPONSE;
    }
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
        return 1;

    int listenfd = set_up_server_socket(addr, BACKLOG);

    free(addr);

    if (listenfd < 0)
        return 1;

    if (listenfd >= FD_SETSIZE ||
        set_nonblocking(listenfd) < 0)
    {
        close(listenfd);
        return 1;
    }

    printf("Reverse proxy listening on port %d\n",
           PROXY_PORT);

    while (1)
    {
        fd_set read_fds;
        fd_set write_fds;

        FD_ZERO(&read_fds);
        FD_ZERO(&write_fds);

        FD_SET(listenfd, &read_fds);

        int maxfd = listenfd;

        for (int fd = 0; fd < FD_SETSIZE; fd++)
        {
            Client *client = &clients[fd];

            if (client->state == UNUSED)
                continue;

            if (fd > maxfd)
                maxfd = fd;

            int backendfd = client->backendfd;

            if (backendfd > maxfd)
                maxfd = backendfd;

            switch (client->state)
            {
            case READING_REQUEST:
                FD_SET(fd, &read_fds);
                break;

            case CONNECTING_BACKEND:
            case SENDING_REQUEST:
                FD_SET(backendfd, &write_fds);
                break;

            case READING_RESPONSE:
                FD_SET(backendfd, &read_fds);
                break;

            case SENDING_RESPONSE:
                FD_SET(fd, &write_fds);
                break;

            default:
                break;
            }
        }

        struct timeval timeout = {1, 0};

        int ready = select(
            maxfd + 1,
            &read_fds,
            &write_fds,
            NULL,
            &timeout);

        if (ready < 0)
        {
            if (errno == EINTR)
                continue;

            perror("select");
            break;
        }

        if (FD_ISSET(listenfd, &read_fds))
        {
            int fd = accept(listenfd, NULL, NULL);

            if (fd >= 0)
            {
                if (fd >= FD_SETSIZE ||
                    active_clients >= MAX_CLIENTS ||
                    set_nonblocking(fd) < 0)
                {
                    close(fd);
                }
                else
                {
                    Client *client = &clients[fd];

                    memset(client, 0, sizeof(*client));

                    client->state = READING_REQUEST;
                    client->backendfd = -1;
                    client->deadline =
                        time(NULL) + REQUEST_TIMEOUT;

                    active_clients++;

                    printf("Client connected: %d\n", fd);
                }
            }
        }

        for (int fd = 0; fd < FD_SETSIZE; fd++)
        {
            Client *client = &clients[fd];

            if (client->state == UNUSED)
                continue;

            if (time(NULL) >= client->deadline)
            {
                if (client->state == SENDING_RESPONSE)
                    close_client(fd);
                else if (client->state == READING_REQUEST)
                    error_response(fd, 408, "Request Timeout");
                else
                    error_response(fd, 504, "Gateway Timeout");

                continue;
            }

            int backendfd = client->backendfd;

            switch (client->state)
            {
            case READING_REQUEST:
                if (FD_ISSET(fd, &read_fds))
                    read_request(fd, head);
                break;

            case CONNECTING_BACKEND:
                if (FD_ISSET(backendfd, &write_fds))
                    finish_connect(fd);
                break;

            case SENDING_REQUEST:
                if (FD_ISSET(backendfd, &write_fds))
                    send_request(fd);
                break;

            case READING_RESPONSE:
                if (FD_ISSET(backendfd, &read_fds))
                    read_response(fd);
                break;

            case SENDING_RESPONSE:
                if (FD_ISSET(fd, &write_fds))
                    send_response(fd);
                break;

            default:
                break;
            }
        }
    }

    for (int fd = 0; fd < FD_SETSIZE; fd++)
    {
        if (clients[fd].state != UNUSED)
            close_client(fd);
    }

    close(listenfd);

    return 0;
}