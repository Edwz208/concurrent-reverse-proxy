#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "http.h"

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
    char *host = parse_header(buf, "Host:", 5);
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

int http_set_request_id(char *buf, int *buf_len, int capacity, int header_end, char *request_id) {
    char *line = strstr(buf, "\r\n");

    if (line == NULL) {
        return -1;
    }

    line += 2;

    while (line < buf + header_end - 2) {
        char *end = strstr(line, "\r\n");

        if (end == NULL) {
            return -1;
        }

        if (strncasecmp(line, "X-Request-ID:", 13) == 0) {
            char *value = line + 13;

            while (value < end && (*value == ' ' || *value == '\t')) {
                value++;
            }

            size_t len = end - value;

            if (len == 0 || len >= HTTP_REQUEST_ID_SIZE) {
                return -1;
            }

            for (size_t i = 0; i < len; i++) {
                unsigned char ch = value[i];

                if (ch < 33 || ch > 126) {
                    return -1;
                }
            }

            memcpy(request_id, value, len);
            request_id[len] = '\0';

            return 0;
        }

        line = end + 2;
    }

    char header[96];

    int len = snprintf(header, sizeof(header), "X-Request-ID: %s\r\n", request_id);

    if (len < 0 || len >= (int)sizeof(header)) {
        return -1;
    }

    if (*buf_len + len >= capacity) {
        return -1;
    }

    int pos = header_end - 2;

    memmove(buf + pos + len, buf + pos, *buf_len - pos);
    memcpy(buf + pos, header, len);

    *buf_len += len;
    buf[*buf_len] = '\0';

    return 0;
}

int http_replace_request_id(char *buf, int *buf_len, int capacity, int header_end,
                            const char *request_id) {
    char *line = strstr(buf, "\r\n");

    if (line == NULL) {
        return -1;
    }

    line += 2;

    /* Remove existing X-Request-ID headers. */
    while (line < buf + header_end - 2) {
        char *end = strstr(line, "\r\n");

        if (end == NULL) {
            return -1;
        }

        if (strncasecmp(line, "X-Request-ID:", 13) == 0) {
            int removed = (int)(end + 2 - line);

            memmove(line, end + 2, *buf_len - (end + 2 - buf));

            *buf_len -= removed;
            header_end -= removed;
            buf[*buf_len] = '\0';

            continue;
        }

        line = end + 2;
    }

    char header[96];

    int len = snprintf(header, sizeof(header), "X-Request-ID: %s\r\n", request_id);

    if (len < 0 || len >= (int)sizeof(header) || *buf_len + len >= capacity) {
        return -1;
    }

    int pos = header_end - 2;

    memmove(buf + pos + len, buf + pos, *buf_len - pos);
    memcpy(buf + pos, header, len);

    *buf_len += len;
    buf[*buf_len] = '\0';

    return 0;
}

int http_replace_connection_header(char *buf, int *buf_len, int capacity, int header_end,
                                   const char *value) {
    char *line = strstr(buf, "\r\n");

    if (line == NULL || value == NULL) {
        return -1;
    }

    line += 2;

    /* Remove existing Connection headers. */
    while (line < buf + header_end - 2) {
        char *end = strstr(line, "\r\n");

        if (end == NULL) {
            return -1;
        }

        if (strncmp(line, "Connection:", 11) == 0) {
            int removed = (int)(end + 2 - line);

            memmove(line, end + 2, *buf_len - (end + 2 - buf));

            *buf_len -= removed;
            header_end -= removed;
            buf[*buf_len] = '\0';

            continue;
        }

        line = end + 2;
    }

    char header[64];
    int len = snprintf(header, sizeof(header), "Connection: %s\r\n", value);

    if (len < 0 || len >= (int)sizeof(header) || *buf_len + len >= capacity) {
        return -1;
    }

    int pos = header_end - 2;

    memmove(buf + pos + len, buf + pos, *buf_len - pos);
    memcpy(buf + pos, header, len);

    *buf_len += len;
    buf[*buf_len] = '\0';

    return 0;
}