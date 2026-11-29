#include <stdio.h>
#include <string.h>

#include "http_parser.h"

#define HOST "localhost"

/*
 * Search the first n characters of buf for a network newline (\r\n).
 * Return one plus the index of the '\n' of the first network newline,
 * or -1 if no network newline is found. The return value is the index into buf
 * where the current line ends.
 */
int find_network_newline(const char *buf, int n) {
	for (int i = 0; i < n - 1; i++) {
		if (buf[i] == '\r' && buf[i+1] == '\n') {
			return i + 1 + 1;
		}
	}
    return -1;
}

/*
 * Search the first n characters of buf for two consecutive network newlines (\r\n\r\n).
 * This indicates the end of the header.
 * Return one plus the index of the '\n' of the second network newline of the first pair in the buffer,
 * or -1 if no pair is found. 
 */
int find_header_end(const char *buf, int n) {
    for (int i = 0; i < n - 3; i++) {
        if (buf[i] == '\r' && buf[i + 1] && buf[i + 2] == '\r' && buf[i + 3] == '\n') {
            return i + 4;
        }
    }
    return -1;
}

int parse_request_line(const char *buf, HttpRequest *request) {
    char method[16];
    char route[256];
    char version[16];
    int parsed = sscanf(buf, "%15s %255s %15s", method, route, version);


    if (parsed != 3) {
        return -1;
    }
    if (strcmp(version, "HTTP/1.1") != 0) {
        return -1;
    }
    if (strcmp(method, "GET") != 0 || strcmp(method, "POST") != 0 
        || strcmp(method, "DELETE") != 0 || strcmp(method, "UPDATE") != 0) {
        return -1;
    }
    strcpy(request->host, HOST);
    strcpy(request->method, method);
    strcpy(request->route, route);
    strcpy(request->version, version);

    return 0;
}

// char *parse_header(const char *buf, int header_len, const char *name, char *value, int value_size) {

// }