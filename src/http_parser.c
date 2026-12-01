#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "http_parser.h"

int find_network_newline(const char *buf, int n) {
    if (buf == NULL || n <= 0) {
        return -1;
    }
	for (int i = 0; i < n - 1; i++) {
		if (buf[i] == '\r' && buf[i+1] == '\n') {
			return i + 1 + 1;
		}
	}
    return -1;
}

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

char *parse_header(const char *buf, const char *name, int name_size) {
    if (buf == NULL || name == NULL) {
        return NULL;
    }
    if (name_size <= 0) {
        return NULL;
    }
    const char *header_start = strstr(buf, name);
    if (header_start == NULL) {
        return NULL;
    }

    const char *value_start = header_start + name_size;
    while (*value_start == ' ' || *value_start == '\t') {
        value_start++;
    }

    const char *value_end = strstr(value_start, "\r\n");
    if (value_end == NULL) {
        return NULL;
    }

    size_t value_length = value_end - value_start;
    char *value = malloc(value_length + 1);
    if (value == NULL) {
        return NULL;
    }
    strncpy(value, value_start, value_length);
    value[value_length] = '\0';

    return value;
}

int parse_request_line(const char *buf, HttpRequest *request) {
    if (buf == NULL || request == NULL) {
        return -1;
    }
    char method[HTTP_METHOD_SIZE];
    char route[HTTP_ROUTE_SIZE];
    char version[HTTP_VERSION_SIZE];
    int parsed = sscanf(buf, "%" STR(METHOD_LENGTH) "s %" STR(ROUTE_LENGTH) "s %" STR(VERSION_LENGTH) "s", method, route, version);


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
    char *host = parse_header(buf, "Host:", 4);
    if (host == NULL) {
        return -1;
    }
    strncpy(request->host, host, HOST_LENGTH);
    request->host[HOST_LENGTH] = '\0';
    free(host);

    strncpy(request->method, method, METHOD_LENGTH);
    request->method[METHOD_LENGTH] = '\0';

    strncpy(request->route, route, ROUTE_LENGTH);
    request->route[ROUTE_LENGTH] = '\0';

    strncpy(request->version, version, VERSION_LENGTH);
    request->version[VERSION_LENGTH] = '\0';

    return 0;
}

int parse_response_line(const char *buf, HttpResponse *response) {
    if (buf == NULL || response == NULL) {
        return -1;
    }
    char version[HTTP_VERSION_SIZE];
    int parsed = sscanf(buf, "%" STR(VERSION_LENGTH) "s %d %" STR(REASON_LENGTH)"[^\r\n]",version, &response->status_code, response->reason);

    if (parsed != 3) {
        return -1;
    }

    if (strcmp(version, "HTTP/1.1") != 0) {
        return -1;
    }

    strncpy(response->version, version, VERSION_LENGTH);
    response->version[VERSION_LENGTH] = '\0';

    return 0;
}