#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <netdb.h>
#include <arpa/inet.h>
#include <stdbool.h>

#include "../socket.h"
#include "../http.h"
#include "../constants.h"

#define ROUTE "/"

int main(int argc, char **argv) {
    if (argc != 3) {
        fprintf(stderr, "Usage: %s <hostname> <port>\n", argv[0]);
        exit(1);
    }
    size_t len = strlen(argv[1]);
    if (len == 0 || len > HOST_LENGTH) {
        fprintf(stderr, "Error: hostname must be 1 to " STR(HOST_LENGTH) " characters.\n");
        return 1;
    }

    char *endptr = NULL;
    errno = 0;
    long val = strtol(argv[2], &endptr, 10);

    if (errno == ERANGE || val < 1 || val > 65535) {
        fprintf(stderr, "Error: Port must be between 1 and 65535.\n");
        return 1;
    }
    if (*endptr != '\0') {
        fprintf(stderr, "Error: Invalid characters in port '%s'.\n", argv[2]);
        return 1;
    }

    int port = (int)val;
    int soc = connect_to_server(port, argv[1]);
    if (soc < 0) {
        exit(1);
    }   

    char request[REQ_BUF_SIZE];
    snprintf(request, sizeof(request),
             "GET %s HTTP/1.1\r\n"
             "Host: %s:%d\r\n"
             "Connection: close\r\n"
             "Content-Length: 10\r\n"
             "\r\n"
             "BODY TEST\n",
             ROUTE, argv[1], port);

    if (write(soc, request, strlen(request)) == -1) {
        perror("write");
        close(soc);
        return 1;
    }

    // Assumes that there won't be RESP_BUF_SIZE bytes before network newline
    char buffer[RESP_BUF_SIZE] = {'\0'};
    ssize_t bytes_received;
    int inbuf = 0;
    int room = sizeof(buffer) - 1;
    char *after = buffer;
    printf("----------HEADERS----------\n");
    bool header_flag = true;

    while ((bytes_received = read(soc, after, room)) > 0) {
        inbuf += bytes_received;
        if (header_flag) {
            int where;
            while ((where = find_network_newline(buffer, inbuf)) > 0) {
                if (where == 2) {
                    // The line itself is just "\r\n" indicates end of headers
                    header_flag = false;
                    inbuf -= 2;
                    memmove(buffer, buffer + 2, inbuf);
                    printf("---------BODY--------\n");
                    break;
                }
                buffer[where-2] = '\0';
                printf("%s\n", buffer);
                inbuf -= where;
                memmove(buffer, buffer + where, inbuf);
            }
        }
        if (!header_flag) {
            buffer[inbuf] = '\0';
            printf("%s", buffer);
            inbuf = 0;
        }
        after = buffer + inbuf;
	    room = RESP_BUF_SIZE - inbuf - 1;
    }

    if (bytes_received == -1) {
        perror("read");
        close(soc);
        exit(1);
    }

    close(soc);

    return 0;
}
