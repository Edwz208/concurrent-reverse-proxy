#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/select.h>

#include "../socket.h"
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
    char *route;
    // if (c->id == 3) {
    //     route = "/application_error";
    // }
    // else {
    //     route = "/";
    // }
    route = "/";
    snprintf(c->req_buf, sizeof(c->req_buf), 
        "GET %s HTTP/1.1\r\n"
        "Host: %s:%d\r\n"
        "Content-Length: 10\r\n"
        "X-Request-ID: %d\r\n"
        "Connection: %s\r\n"
        "\r\n"
        "BODY TEST\n",
        route, PROXY_HOST, PROXY_PORT, c->id, connection_type);
    c->req_len = strlen(c->req_buf);
}

int main() {
    for (int i = 0; i < NUM_CLIENTS; i++) {
        client *c = &clients[i]; // required as to modify in-place
        c->id = i;
        c->start_time = time(NULL);
        c->state = SENDING_REQ;
        build_request(c);
        // Select roughly a third to have keep alive with two HTTP requests over same TCP connection
        if (i % 3 == 0) {
            c->keep_alive = true;
            c->requests_left = 2;
        }
        else {
            c->keep_alive = false;
            c->requests_left = 1;
        }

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
                    curr_client->req_len - curr_client->req_len_sent, 0)) < 0) {
                    perror("send");
                    close(curr_client->fd);
                    exit(1);
                }
                curr_client->req_len_sent = curr_client->req_len_sent + n;
                if (curr_client->req_len_sent == curr_client->req_len) {
                    curr_client->state = READING_RESP;
                }
            }
            else if (FD_ISSET(clients[i].fd, &rset)) {
                curr_client = &clients[i];
                ssize_t n;
                if ((n = read(curr_client->fd, curr_client->resp_buf + curr_client->resp_len, sizeof(curr_client->resp_buf) - curr_client->resp_len - 1)) < 0) {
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
                }
            }
        }
        
    }
}