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
    if (buf == NULL) {
        return -1;
    }
    for (int i = 0; i < n - 3; i++) {
        if (buf[i] == '\r' && buf[i + 1] == '\n' && buf[i + 2] == '\r' && buf[i + 3] == '\n') {
            return i + 4;
        }
    }
    return -1;
}

/*
 * Updates HttpRequest request to contain the appropriate HTTP method, route, and version.
 * Return -1 it doesn't match the correct version or methods available.
 */
int parse_request_line(const char *buf, HttpRequest *request) {
    if (buf == NULL || request == NULL) {
        return -1;
    }
    char method[sizeof(request->method)];
    char route[sizeof(request->route)];
    char version[sizeof(request->version)];
    int parsed = sscanf(buf, "%15s %255s %15s", method, route, version);


    if (parsed != 3) {
        return -1;
    }
    if (strcmp(version, "HTTP/1.1") != 0) {
        return -1;
    }
    if (strcmp(method, "GET") != 0 && strcmp(method, "POST") != 0 
        && strcmp(method, "DELETE") != 0 && strcmp(method, "UPDATE") != 0) {
        return -1;
    }
    strncpy(request->host, HOST, sizeof(request->host) - 1);
    request->host[sizeof(request->host) - 1] = '\0';
    strncpy(request->method, method, sizeof(request->method) - 1);
    request->method[sizeof(request->method) - 1] = '\0';
    strncpy(request->route, route, sizeof(request->route) - 1);
    request->route[sizeof(request->route) - 1] = '\0';
    strncpy(request->version, version, sizeof(request->version) - 1);
    request->version[sizeof(request->version) - 1] = '\0';

    return 0;
}

/*
 * Updates HttpResponse response to contain the appropriate HTTP status code, reason, and version.
 * Return -1 it doesn't match the correct version or methods available.
 */
int parse_response_line(const char *buf, HttpResponse *response) {
    if (buf == NULL || response == NULL) {
        return -1;
    }
    int parsed = sscanf(buf, "%15s %d %63[^\r\n]",response->version, &response->status_code, response->reason);

    if (parsed != 3) {
        return -1;
    }

    return 0;
}

// char *parse_header(const char *buf, int header_len, const char *name, char *value, int value_size) {

// }