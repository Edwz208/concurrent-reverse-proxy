#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/select.h>
#include <stdbool.h>

#include "../socket.h"
#include "../http.h"
#include "../constants.h"

#define NUM_CLIENTS 5

enum ClientState { SENDING_REQ, READING_RESP, DONE };

typedef struct client {
    int id;
    int fd;
    enum ClientState state;
    
    bool keep_alive;
    int requests_left;

    char req_buf[REQ_BUF_SIZE];
    int req_len;
    int req_len_sent;

    char resp_buf[RESP_BUF_SIZE];
    int resp_len;

    time_t delay_until;   // Used to stagger requests or simulate a slow client
    time_t start_time;
} client;

client clients[NUM_CLIENTS];

void build_request(client *c) {
    c->req_len = 0;
    c->req_buf[0] = '\0';
    c->resp_buf[0] = '\0';
    c->resp_len = 0;
    c->req_len_sent = 0;
    char *connection_type;
    if (c->keep_alive && c->requests_left > 1) {
        connection_type = "keep-alive";
    }
    else {
        connection_type = "close";
    }
    // For demo sake these correspond to the backends in config, the actual routes have not been set up apart from /
    const char *routes[NUM_CLIENTS] = { "/api", "/slow", "/error", "/", "/unknown" };
    const char *route = routes[c->id % NUM_CLIENTS];
    snprintf(c->req_buf, sizeof(c->req_buf), 
        "GET %s HTTP/1.1\r\n"
        "Host: %s:%d\r\n"
        "Content-Length: 10\r\n"
        "X-Request-ID: client-%d-req-%d\r\n"
        "Connection: %s\r\n"
        "\r\n"
        "BODY TEST\n",
        route, PROXY_HOST, PROXY_PORT, c->id, c->requests_left, connection_type);
    c->req_len = strlen(c->req_buf);
}

int main() {
    for (int i = 0; i < NUM_CLIENTS; i++) {
        client *c = &clients[i]; // required as to modify in-place
        c->id = i;
        c->start_time = time(NULL);
        c->state = SENDING_REQ;
        // Select roughly a third to have keep alive with two HTTP requests over same TCP connection
        if (i % 3 == 0) {
            c->keep_alive = true;
            c->requests_left = 2;
        }
        else {
            c->keep_alive = false;
            c->requests_left = 1;
        }
        build_request(c);

        // Delay the first half to show that even while delayed the rest of the connections 
        // made afterward will finish without being blocked.
        if (i <= NUM_CLIENTS / 2) {
            c->delay_until = time(NULL) + 5 - i;
        }
        else {
            c->delay_until = time(NULL);
        }

        if ((c->fd = connect_to_server(PROXY_PORT, PROXY_HOST)) == -1) {
            exit(1);
        }
    }


    int maxfd, nready;
    struct timeval tv;
    client *curr_client;
    fd_set rset;
    fd_set wset;
    int remaining = NUM_CLIENTS;

    while (remaining > 0) {
        // No need for allset because we know how many clients there are
        FD_ZERO(&rset);
        FD_ZERO(&wset);
        tv.tv_sec = 1;
        tv.tv_usec = 0;
        maxfd = -1;
        for (int i = 0; i < NUM_CLIENTS; i++) {
            if (clients[i].state == SENDING_REQ) {
                if (time(NULL) >= clients[i].delay_until) {
                    FD_SET(clients[i].fd, &wset);
                }
                // Calculate timeout for sending req using the next delay
                if (time(NULL) < clients[i].delay_until && tv.tv_sec < clients[i].delay_until && clients[i].state != DONE) {
                    tv.tv_sec = clients[i].delay_until - time(NULL);
                }
            }
            else if (clients[i].state == READING_RESP) {
                // No delay on reading
                FD_SET(clients[i].fd, &rset);
            }
            if (maxfd <= clients[i].fd && clients[i].state != DONE) {
                maxfd = clients[i].fd;
            }

        }

        if ((nready = select(maxfd + 1, &rset, &wset, NULL, &tv)) < 0) {
            perror("select");
            exit(1);
        }

        for (int i = 0; i < NUM_CLIENTS; i++) {
            if (FD_ISSET(clients[i].fd, &wset) || (time(NULL) >= clients[i].delay_until && clients[i].state == SENDING_REQ)) {
                curr_client = &clients[i];
                ssize_t n;
                if ((n = send(curr_client->fd, curr_client->req_buf + curr_client->req_len_sent, 
                    curr_client->req_len - curr_client->req_len_sent, 0)) <= 0) {
                    if (n < 0) {
                        perror("send");
                    } else {
                        fprintf(stderr, "Client %d: send returned 0\n", curr_client->id);
                    }
                    close(curr_client->fd);
                    curr_client->state = DONE;
                    remaining--;
                    continue;
                }
                curr_client->req_len_sent = curr_client->req_len_sent + n;
                if (curr_client->req_len_sent == curr_client->req_len) {
                    curr_client->state = READING_RESP;
                }
            }
            else if (FD_ISSET(clients[i].fd, &rset)) {
                curr_client = &clients[i];
                int room = (int)sizeof(curr_client->resp_buf) - curr_client->resp_len - 1;
                if (room <= 0) {
                    fprintf(stderr, "Client %d: response buffer full\n", curr_client->id);
                    close(curr_client->fd);
                    curr_client->state = DONE;
                    remaining--;
                    continue;
                }
                ssize_t n;
                if ((n = read(curr_client->fd, curr_client->resp_buf + curr_client->resp_len, room)) < 0) {
                    remaining += -1;
                    curr_client->state = DONE;
                    perror("read");
                    close(curr_client->fd);
                }
                else if (n == 0) {
                    curr_client->state = DONE;
                    remaining += -1;
                    curr_client->resp_buf[curr_client->resp_len] = '\0';
                    printf("Client %d: %s\n", curr_client->id, curr_client->resp_buf);
                    close(curr_client->fd);
                }
                else if (n > 0) {
                    curr_client->resp_len += n;
                    curr_client->resp_buf[curr_client->resp_len] = '\0';

                    int header_end = find_header_end(curr_client->resp_buf, curr_client->resp_len);
                    if (header_end > 0) {
                        long content_len = 0;
                        char *cl = parse_header(curr_client->resp_buf, "Content-Length:", 15);
                        if (cl != NULL) {
                            content_len = strtol(cl, NULL, 10);
                            free(cl);
                        }
                        if (curr_client->resp_len >= header_end + content_len) {
                            printf("Client %d (left=%d): %s\n", curr_client->id,
                                   curr_client->requests_left, curr_client->resp_buf);
                            curr_client->requests_left--;
                            if (curr_client->keep_alive && curr_client->requests_left > 0) {
                                build_request(curr_client);
                                curr_client->state = SENDING_REQ;
                                curr_client->delay_until = time(NULL);
                            } else {
                                curr_client->state = DONE;
                                remaining--;
                                close(curr_client->fd);
                            }
                        }
                    }
                }
            }
        }
        
    }
}