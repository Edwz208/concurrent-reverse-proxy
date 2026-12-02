#ifndef SERVER_H
#define SERVER_H

#include <time.h>

// Assume that header does not contain more than CLIENT_BUF - 1 bytes
#define CLIENT_BUF 4000

#ifndef PORT
    #define PORT 50995
#endif

enum RequestState {
    READING_HEADERS,
    READING_BODY
};

struct client {
    int fd;
    char buf[CLIENT_BUF];
    char header_buf[CLIENT_BUF];
    int header_buf_len;
    int buf_len;
    enum RequestState state;
    HttpRequest request;
    struct in_addr ipaddr;
    time_t time_of_response;
    time_t last_activity;
    struct client *next; // Maintain a linked list of connected clients
};

enum BackendStatus {
    HEALTHY,
    SLOW,
    UNHEALTHY,
    APPLICATION_FAILURE
};


extern enum BackendStatus status;


#endif