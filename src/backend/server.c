#include <stdio.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <errno.h>
#include <time.h>
#include <sys/wait.h>
#include <signal.h>

#include "../socket.h"
#include "../http.h"
#include "server.h"
#include "../backend_registry.h"

static struct client *add_client(struct client *top, int fd, struct in_addr addr);
static struct client *remove_client(struct client *top, int fd);
static int handle_client(struct client *p);
static int bind_and_listen(int port);
static char *determine_server_response(struct client *p);
static int write_all(int fd, const char *buf, size_t len);

static Backend *backend;

int main(int argc, char *argv[]) {
    if (argc != 2) {
        fprintf(stderr, "Usage: %s <filename>\n", argv[0]);
        exit(1);
    }
    Backend *top = add_backends_from_config(argv[1]);
    if (top == NULL) {
        exit(1);
    }
    int clientfd, maxfd, nready;
    struct client *p;
    struct client *head = NULL;
    socklen_t len;
    struct sockaddr_in q;
    struct timeval tv;
    fd_set allset;
    fd_set rset;

    backend = top;
    while (backend != NULL) {
        fflush(stdout);
        pid_t pid = fork();
        if (pid == -1) {
            perror("fork failed");
            exit(1);
        }
        else if (pid == 0) {
            break;
        }
        else {
            printf("PID %d Backend %s:%d, %s\n", 
                pid, backend->host, backend->port, healthtostr(backend->status));
            backend = backend->next;
        }
    }
    if (backend == NULL) {
        printf("\n");
        signal(SIGINT, SIG_IGN);
        while (wait(NULL) > 0) {
            ; // wait for all children to exit
        }
        free_backends(top);
        exit(0);
    }

    signal(SIGPIPE, SIG_IGN);

    int listenfd = bind_and_listen(backend->port); // sets up a listening socket
    if (listenfd < 0) {
        exit(1);
    }
    /*
     * Initialize allset and add listenfd to the
     * set of file descriptors passed into select
     *
     * allset is the set of all file descriptors that we are interested in.
     * We add listenfd to this set so that select can monitor it for incoming
     * connections.
     *
     * The reason we have this idea of allset is so that
     * we can easily reset rset before each call to select.
     * Remember, rset is modified after each call to select.
     *
     */
    FD_ZERO(&allset);
    FD_SET(listenfd, &allset);
    maxfd = listenfd; // listenfd is the largest fd open at this point
    while (1) {
        rset = allset; // Reset rset to allset before each call to select

        // Similar to rset, timeout is also modified by select,
        // so we reset it each time before calling select.
        tv.tv_sec = 10;
        tv.tv_usec = 0;

        time_t now = time(NULL);
        for (p = head; p != NULL; p = p->next) {
            if (backend->status == SLOW && p->state == READING_BODY && p->time_of_response > 0) {
                time_t rem = p->time_of_response - now;
                if (rem <= 0) {
                    tv.tv_sec = 0;
                    break;
                }
                if (rem < tv.tv_sec) {
                    tv.tv_sec = rem;
                }
            }
        }
        long timeout_sec = tv.tv_sec;
        nready = select(maxfd + 1, &rset, NULL, NULL, &tv);
        if (nready == 0) {
            printf("No response from clients in %ld seconds\n", timeout_sec);
        }

        if (nready == -1) {
            if (errno ==
                EINTR) { // This is better because select can return -1 on interrupting syscall
                continue;
            }

            perror("select");
            exit(1);
        }

        /*
         * select returns the number of file descriptors that are ready for I/O,
         * but to know which ones are ready, we need to check rset by using FD_ISSET
         * on each file descriptor we are interested in.
         *
         * If FD_ISSET returns true, then we can do what we want with that file descriptor.
         */
        if (FD_ISSET(listenfd, &rset)) { // FD_ISSET returns true if listenfd is ready
            len = sizeof(q);
            if ((clientfd = accept(listenfd, (struct sockaddr *)&q, &len)) < 0) {
                perror("accept");
                continue;
            }
            if (clientfd >= FD_SETSIZE) {
                close(clientfd);
                continue;
            }

            // Add the new client to the set of file descriptors to monitor
            // and update maxfd if necessary. We MUST use this if-statement
            // because clientfd could be any valid file descriptor, not just maxfd + 1,
            // since we close file descriptors as clients disconnect.
            FD_SET(clientfd, &allset);
            if (clientfd > maxfd) {
                maxfd = clientfd;
            }
            printf("[Backend %d] Successful client connection from %s with fd %d\n", backend->port, inet_ntoa(q.sin_addr), clientfd);
            head = add_client(head, clientfd, q.sin_addr);
        }

        // Check the client file descriptors to see if they are ready for reading
        for(int i = 0; i <= maxfd; i++) {
            if (FD_ISSET(i, &rset)) {
                for (p = head; p != NULL; p = p->next) {
                    if (p->fd == i) {
                        int result = handle_client(p);

                        /* If result is < 0 then the client has closed or invalid HTTP */
                        if (result <= 0) {
                            int tmp_fd = p->fd;
                            head = remove_client(head, p->fd);
                            FD_CLR(tmp_fd, &allset); // Clear the file descriptor from allset
                            close(tmp_fd);           // Remember to close the file descriptor!

                            // Recompute maxfd
                            maxfd = listenfd;
                            for (struct client *curr = head; curr != NULL; curr = curr->next) {
                                if (curr->fd > maxfd) {
                                    maxfd = curr->fd;
                                }
                            }
                        }
                        break;
                    }
                }
            }
        }

        // After select inside loop
        p = head;
        while (p != NULL) {
            struct client *p_next = p->next;
            if (backend->status == SLOW && p->state == READING_BODY && time(NULL) >= p->time_of_response) {
                char *response = determine_server_response(p);
                if (response != NULL) {
                    if (write_all(p->fd, response, strlen(response)) == -1) {
                        perror("write");
                    }
                    printf("[Backend %d] Response: \n%s\n", backend->port, response);
                    int tmp_fd = p->fd;
                    head = remove_client(head, p->fd);
                    FD_CLR(tmp_fd, &allset);
                    close(tmp_fd);
                    maxfd = listenfd;
                    for (struct client *curr = head; curr != NULL; curr = curr->next) {
                        if (curr->fd > maxfd) {
                            maxfd = curr->fd;
                        }
                    }
                }
            }
            p = p_next;
        }
    }
    return 0;
}

// Need to deal with closing connections vs persisting
int handle_client(struct client *p) {
    int room = REQ_BUF_SIZE - p->buf_len - 1;
    if (room <= 0) {
        return -1;
    }
    int bytes_read = read(p->fd, &p->buf[p->buf_len], room);

    if (bytes_read > 0) {
        p->buf_len += bytes_read;
        p->buf[p->buf_len] = '\0';

        if (strstr(p->buf, "\r\n\r\n") != NULL && p->state == READING_HEADERS) {
            p->state = READING_BODY;
            int after = find_header_end(p->buf, p->buf_len);
            if (after < 0) {
                return -1;
            }
            memmove(p->header_buf, p->buf, after);
            p->header_buf[after] = '\0';
            if (parse_request_line(p->header_buf, &(p->request)) < 0) {
                return -1;
            }
            int body_bytes_left = p->buf_len - after;
            memmove(p->buf, p->buf + after, body_bytes_left);

            p->buf_len = body_bytes_left;
            p->buf[p->buf_len] = '\0';
            printf("[Backend %d] Received Request\n%s", backend->port, p->header_buf);
        }
        if (p->state == READING_BODY) {
            if (p->buf_len != 0) {  
                printf("%s\n", p->buf);
            }

            char *response = determine_server_response(p);

            if (response == NULL) {
                return 5;
            }

            if (write_all(p->fd, response, strlen(response)) == -1) {
                perror("write");
                return -1;
            }
            printf("[Backend %d] Response: %s", backend->port, response);
            return 0;
        }

        return bytes_read;
    } else if (bytes_read == 0) {
        // socket is closed
        printf("Disconnect from %s\n", inet_ntoa(p->ipaddr));
        return 0;
    } else { // shouldn't happen
        perror("read");
        return -1;
    }
}

static int write_all(int fd, const char *buf, size_t len) {
    size_t total = 0;
    while (total < len) {
        ssize_t n = write(fd, buf + total, len - total);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        if (n == 0) {
            return -1;
        }
        total += (size_t)n;
    }
    return 0;
}

static int bind_and_listen(int server_port) {
    // Initialize a struct containing the address of this server, binding server to all ip addresses associated 
    // with this computer on the port defined.
    struct sockaddr_in *self = init_server_addr(server_port);
    if (self == NULL) {
        return -1;
    }

    // Create an fd to listen to new connections.
    int soc = set_up_server_socket(self, 32);
    free(self);
    if (soc < 0) {
        return -1;
    }
    return soc;
}

static struct client *add_client(struct client *top, int fd, struct in_addr addr) {
    struct client *p = malloc(sizeof(struct client));
    if (!p) {
        perror("malloc");
        exit(1);
    }

    p->time_of_response = 0;
    if (backend->status == SLOW) {
        p->time_of_response = time(NULL) + 5;
    }
    p->state = READING_HEADERS;
    p->fd = fd;
    p->last_activity = time(NULL);
    p->buf_len = 0;
    p->buf[0] = '\0';
    p->ipaddr = addr;
    p->next = top;
    top = p;
    return top;
}

static struct client *remove_client(struct client *top, int fd) {
    struct client **p;
    if (top == NULL) {
        return NULL;
    }
    for (p = &top; *p && (*p)->fd != fd; p = &(*p)->next)
        ;
    // Now, p points to (1) top, or (2) a pointer to another client
    // This avoids a special case for removing the head of the list
    if (*p) {
        struct client *t = (*p)->next;
        printf("[Backend %d] removing client %d %s\n", backend->port, fd, inet_ntoa((*p)->ipaddr));
        free(*p);
        *p = t;
    } else {
        fprintf(stderr, "Trying to remove fd %d, but I don't know about it\n", fd);
    }
    return top;
}

// Currently same response for every route except /health and /admin?status=
static char *determine_server_response(struct client *p) {
    if (p == NULL) {
        return NULL;
    }
    char *after;
    if ((after = strstr(p->request.route, "/admin?status=")) != NULL) {
        after += strlen("/admin?status=");
        if (strtohealth(after, &(backend->status)) < 0) {
            return "HTTP/1.1 422 UNPROCESSABLE CONTENT\r\nContent-Length: 25\r\nConnection: close\r\n\r\n{status: invalid update}\n";
        }
        return "HTTP/1.1 200 OK\r\nContent-Length: 18\r\nConnection: close\r\n\r\n{status: "
               "updated}\n";
    }
    if (strcmp(p->request.route, "/health") == 0) {
        if (backend->status == UNHEALTHY) {
            return "HTTP/1.1 503 Service Unavailable\r\nContent-Length: 20\r\nConnection: close\r\n\r\nService Unavailable\n";
        }
        return "HTTP/1.1 200 OK\r\nContent-Length: 13\r\nConnection: close\r\n\r\n{status: ok}\n";
    }

    switch (backend->status) {
        // Add null terminator's to avoid issue with printf buffered output
        case HEALTHY:
            return "HTTP/1.1 200 OK\r\nContent-Length: 14\r\nConnection: close\r\n\r\n<html></html>\n";
        case SLOW:
            if (time(NULL) >= p->time_of_response) {
                return "HTTP/1.1 200 OK\r\nContent-Length: 14\r\nConnection: close\r\n\r\n<html></html>\n";
            }
            return NULL;
        case UNHEALTHY:
            return "HTTP/1.1 500 Internal Server Error\r\nContent-Length: 26\r\nConnection: close\r\n\r\n<html>Server Error</html>\n";
        case APPLICATION_FAILURE:
            return "HTTP/1.1 503 Service Unavailable\r\nContent-Length: 33\r\nConnection: close\r\n\r\n<html>Service Unavailable</html>\n";
        default:
            return "HTTP/1.1 500 Internal Server Error\r\nContent-Length: 26\r\nConnection: close\r\n\r\n<html>Server Error</html>\n";
    }
}
