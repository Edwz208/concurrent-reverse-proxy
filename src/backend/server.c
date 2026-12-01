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

#include "../socket.h"
#include "../http_parser.h"
#include "server.h"

enum BackendStatus status;

static struct client *add_client(struct client *top, int fd, struct in_addr addr);
static struct client *remove_client(struct client *top, int fd);
static int handle_client(struct client *p);
static int bind_and_listen(void);

int main(int argc, char *argv[]) {
    if (argc != 2) {
        fprintf(stderr, "Usage: %s <status>\n", argv[0]);
        exit(1);
    } 

    if (strcmp(argv[1], "HEALTHY") == 0) {
        status = HEALTHY;
    }
    else if (strcmp(argv[1], "SLOW") == 0) {
        status = SLOW;
    }
    
    else if (strcmp(argv[1], "UNHEALTHY") == 0) {
        status = UNHEALTHY;
    }

    else if (strcmp(argv[1], "APPLICATION_FAILURE") == 0){
        status = APPLICATION_FAILURE;
    }
    
    else {
        fprintf(stderr, "Status must be one of the following:\nHEALTHY\nSLOW\nUNHEALTHY\nAPPLICATION_FAILURE\n");
        exit(1);
    }
    printf("Input flag: %d\n", status);

    int clientfd, maxfd, nready;
    struct client *p;
    struct client *head = NULL;
    socklen_t len;
    struct sockaddr_in q;
    struct timeval tv;
    fd_set allset;
    fd_set rset;

    int i;

    int listenfd = bind_and_listen(); // sets up a listening socket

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

        nready = select(maxfd + 1, &rset, NULL, NULL, &tv);
        if (nready == 0) {
            printf("No response from clients in %ld seconds\n", tv.tv_sec);
            continue;
        }

        if (nready == -1) {
            if (errno == EINTR) { // This is better because select can return -1 on interrupting syscall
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
        if (FD_ISSET(listenfd, &rset)){ // FD_ISSET returns true if listenfd is ready
            printf("a new client is connecting\n");
            len = sizeof(q);
            if ((clientfd = accept(listenfd, (struct sockaddr *)&q, &len)) < 0) {
                perror("accept");
                exit(1);
            }

            // Add the new client to the set of file descriptors to monitor
            // and update maxfd if necessary. We MUST use this if-statement
            // because clientfd could be any valid file descriptor, not just maxfd + 1,
            // since we close file descriptors as clients disconnect.
            FD_SET(clientfd, &allset);
            if (clientfd > maxfd) {
                maxfd = clientfd;
            }
            printf("connection from %s\n", inet_ntoa(q.sin_addr));
            head = add_client(head, clientfd, q.sin_addr);
        }

        // Check the client file descriptors to see if they are ready for reading
        for(i = 0; i <= maxfd; i++) {
            if (FD_ISSET(i, &rset)) {
                for (p = head; p != NULL; p = p->next) {
                    if (p->fd == i) {
                        int result = handle_client(p);

						/* If result is < 0 then the client has closed or invalid HTTP */
                        if (result == -1) {
                            int tmp_fd = p->fd;
                            head = remove_client(head, p->fd);
                            FD_CLR(tmp_fd, &allset); // Clear the file descriptor from allset
                            close(tmp_fd); // Remember to close the file descriptor!
                            if(tmp_fd == maxfd) {
                                maxfd -= 1;
                            }
                        }
                        break;
                    }
                }
            }
        }
    }
    return 0;
}

int handle_client(struct client *p) {
    char outbuf[4096];
    int bytes_read = read(p->fd, &p->buf[p->buf_len], CLIENT_BUF - p->buf_len - 1);

    if (bytes_read > 0) {
        p->buf_len += bytes_read;
        p->buf[p->buf_len] = '\0';
        // printf("Received %d bytes: %s", bytes_read, p->buf);

        if (strstr(p->buf, "\r\n\r\n") != NULL && p->state == READING_HEADERS) {
            p->state = READING_BODY;
            printf("------HEADER--------\n");
            int after = find_header_end(p->buf, p->buf_len);
            memmove(p->header_buf, p->buf, after);
            p->header_buf[after] = '\0';
            if (parse_request_line(p->header_buf, &(p->request)) < 0) {
                return -1;
            }
            int body_bytes_left = p->buf_len - after;
            memmove(p->buf, p->buf + after, body_bytes_left);

            p->buf_len = body_bytes_left;
            p->buf[p->buf_len] = '\0';
            printf("%s\n", p->header_buf);
            printf("------BODY--------\n");
        }
        if (p->state == READING_BODY) {
            printf("%s\n", p->buf);
            char response[512];
            snprintf(response, sizeof(response), 
                "HTTP/1.1 200 OK\r\n"
                "Content-Type: text/plain\r\n"
                "Content-Length: 13\r\n"
                "Connection: close\r\n"
                "\r\n"
                "<html></html>"
            );

            if (send(p->fd, response, strlen(response), 0) == -1) {
                perror("send");
                return -1 ;
            }
        }
        return -1;
    } else if (bytes_read == 0) {
        // socket is closed
        printf("Disconnect from %s\n", inet_ntoa(p->ipaddr));
        sprintf(outbuf, "Goodbye %s\r\n", inet_ntoa(p->ipaddr));
        printf("%s\n", outbuf);
        return -1;
    } else { // shouldn't happen
        perror("read");
        return -1;
    }
}

 /* bind and listen, abort on error
  * returns FD of listening socket
  */
static int bind_and_listen(void) {
    // Initialize a struct containing the address of this server, binding server to all ip addresses associated 
    // with this computer on the port defined.
    struct sockaddr_in *self = init_server_addr(PORT);

    // Create an fd to listen to new connections.
    return set_up_server_socket(self, 1);
}

static struct client *add_client(struct client *top, int fd, struct in_addr addr) {
    struct client *p = malloc(sizeof(struct client));
    if (!p) {
        perror("malloc");
        exit(1);
    }

    printf("Adding client %s\n", inet_ntoa(addr));
    if (status == UNHEALTHY) {
        p->time_of_response = time(NULL) + 5;
    }
    p->state = READING_HEADERS;
    p->fd = fd;
    p->buf_len = 0;
    p->buf[0] = '\0';
    p->ipaddr = addr;
    p->next = top;
    top = p;
    return top;
}

static struct client *remove_client(struct client *top, int fd) {
    struct client **p;

    for (p = &top; *p && (*p)->fd != fd; p = &(*p)->next)
        ;
    // Now, p points to (1) top, or (2) a pointer to another client
    // This avoids a special case for removing the head of the list
    if (*p) {
        struct client *t = (*p)->next;
        printf("Removing client %d %s\n", fd, inet_ntoa((*p)->ipaddr));
        free(*p);
        *p = t;
    } else {
        fprintf(stderr, "Trying to remove fd %d, but I don't know about it\n",
                 fd);
    }
    return top;
}

char *determine_server_response(struct client *p) {
    if (p == NULL) {
        return NULL;
    }
    if (strcmp(p->request.route, "/health") == 0) {
        if (status == UNHEALTHY) {
            return "HTTP/1.1 503 Service Unavailable\r\nContent-Length: 19\r\n\r\nService Unavailable\n";
        }
        return "HTTP/1.1 200 OK\r\nContent-Length: 13\r\nConnection: close\r\n\r\n{status: ok}";
    }

    switch (status) {
        case HEALTHY:
            return "HTTP/1.1 200 OK\r\nContent-Length: 13\r\nConnection: close\r\n\r\n<html></html>";
        case SLOW:
            if (time(NULL) > p->time_of_response) {
                return "HTTP/1.1 200 OK\r\nContent-Length: 13\r\nConnection: close\r\n\r\n<html></html>";
            }
            return NULL;
        case UNHEALTHY:
            return "HTTP/1.1 500 Internal Server Error\r\nContent-Length: 21\r\nConnection: close\r\n\r\n<html>Server Error</html>";
        case APPLICATION_FAILURE:
            return "HTTP/1.1 503 Service Unavailable\r\nContent-Length: 29\r\nConnection: close\r\n\r\n<html>Service Unavailable</html>";
        default:
            return "HTTP/1.1 500 Internal Server Error\r\nContent-Length: 21\r\nConnection: close\r\n\r\n<html>Server Error</html>";
    }
}