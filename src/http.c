#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "http.h"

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