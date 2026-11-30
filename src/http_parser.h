#ifndef _HTTP_PARSER_H_
#define _HTTP_PARSER_H_

typedef struct {
    char method[16];
    char route[256];
    char version[16];   // Currently only HTTP 1.1, may change
    char host[256];     // Only if supports different hosts at a time
} HttpRequest;

typedef struct {
    char version[16];
    int status_code;
    char reason[64];
} HttpResponse;

int find_network_newline(const char *buf, int n);

int find_header_end(const char *buf, int n);

int parse_request_line(const char *buf, HttpRequest *request);

int parse_response_line(const char *buf, HttpResponse *response);

#endif