#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <netdb.h>
#include <arpa/inet.h>

#include "../socket.h"

#define ROUTE "/"
#define MAX_BUFFER_SIZE 4096

int find_network_newline(const char *buf, int n);

int main(int argc, char **argv) {
    if (argc != 3) {
        fprintf(stderr, "Usage: %s <hostname> <port>\n", argv[0]);
        exit(1);
    }
    size_t len = strlen(argv[1]);
    if (len == 0 || len > 32) {
        fprintf(stderr, "Error: hostname must be 1 to 32 characters.\n");
        return 1;
    }

    char *endptr = NULL;
    errno = 0;
    long val = strtol(argv[1], &endptr, 10);

    if (errno == ERANGE || val < 1 || val > 65535) {
        fprintf(stderr, "Error: Port must be between 1 and 65535.\n");
        return 1;
    }
    if (*endptr != '\0') {
        fprintf(stderr, "Error: Invalid characters in port '%s'.\n", argv[1]);
        return 1;
    }

    int port = (int)val;
    int soc = connect_to_server(port, argv[1]);
    if (soc == 1) {
        exit(1);
    }   

    char request[512];
    snprintf(request, sizeof(request),
             "GET %s HTTP/1.1\r\n"
             "Host: %s\r\n"
             "Connection: close\r\n"
             "\r\n",
             ROUTE, argv[1]);

    if (send(soc, request, strlen(request), 0) == -1) {
        perror("send");
        close(soc);
        return 1;
    }

    // Assumes that there won't be MAX_BUFFER_SIZE bytes before network newline
    char buffer[MAX_BUFFER_SIZE] = {'\0'};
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
                    // The line itself is just "\r\n" -> end of headers
                    header_flag = false;
                    inbuf -= 2;
                    memmove(buffer, buffer + 2, inbuf);
                    printf("---------BODY--------\n");
                    break;
                }
                buffer[where-2] = '\0';
                printf("%s\n", buffer);
                inbuf -= where;
                after = buffer + where;
                memmove(buffer, after, inbuf);
            }
        }
        if (!header_flag) {
            buffer[inbuf] = '\0';
            printf("%s", buffer);
            inbuf = 0;
        }
        after = buffer + inbuf;
	    room = MAX_BUFFER_SIZE - inbuf - 1;
    }

    if (bytes_received == -1) {
        perror("read");
        close(soc);
        exit(1);
    }

    close(soc);

    return 0;
}

/*
 * Search the first n characters of buf for a network newline (\r\n).
 * Return one plus the index of the '\n' of the first network newline,
 * or -1 if no network newline is found. The return value is the index into buf
 * where the current line ends.
 * Definitely do not use strchr or other string functions to search here. (Why not?)
 */
int find_network_newline(const char *buf, int n) {
	for (int i = 0; i < n - 1; i++) {
		if (buf[i] == '\r' && buf[i+1] == '\n') {
			return i + 1 + 1;
		}
	}
    return -1;
}