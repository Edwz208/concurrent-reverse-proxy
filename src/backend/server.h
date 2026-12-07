#ifndef SERVER_H
#define SERVER_H

#include <time.h>

#include "../constants.h"
#include "../http.h"

enum RequestState {
    READING_HEADERS,
    READING_BODY
};

struct client {
    int fd;
    char buf[REQ_BUF_SIZE];
    char header_buf[REQ_BUF_SIZE];
    int header_buf_len;
    int buf_len;
    enum RequestState state;
    HttpRequest request;
    struct in_addr ipaddr;
    time_t time_of_response;
    time_t last_activity;
    struct client *next; // Maintain a linked list of connected clients
};

#endif