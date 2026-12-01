#ifndef HTTP_PARSER_H
#define HTTP_PARSER_H

#define STR_HELPER(x) #x
#define STR(x) STR_HELPER(x)
#define HTTP_METHOD_SIZE 16
#define HTTP_ROUTE_SIZE 256
#define HTTP_VERSION_SIZE 16
#define HTTP_HOST_SIZE 256
#define HTTP_REASON_SIZE 64

#define METHOD_LENGTH 255
#define ROUTE_LENGTH  255
#define VERSION_LENGTH 15
#define HOST_LENGTH 255
#define REASON_LENGTH

typedef struct {
    char method[HTTP_METHOD_SIZE];
    char route[HTTP_ROUTE_SIZE];
    char version[HTTP_VERSION_SIZE];   // Currently only HTTP 1.1, may change
    char host[HTTP_HOST_SIZE];     // Only if supports different hosts at a time
} HttpRequest;

typedef struct {
    char version[HTTP_VERSION_SIZE];
    int status_code;
    char reason[HTTP_REASON_SIZE];
} HttpResponse;

/**
 * @brief Searches the first n characters of buf for a network newline (\r\n).
 * 
 * @param buf The buffer to search.
 * @param n The number of characters to search.
 * 
 * @note Preconditions:
 * - buf must point to a buffer containing at least n characters.
 * - n must be non-negative.
 * 
 * @return One plus the index of the '\n' of the first network newline,
 * or -1 if no network newline is found. 
 */
int find_network_newline(const char *buf, int n);

/**
 * @brief Searches the first n characters of buf for two consecutive network newlines (\r\n\r\n).
 * This indicates the end of the header.
 * 
 * @param buf The buffer to search.
 * @param n The number of characters to search.
 * 
 * @note Preconditions:
 * - buf must point to a valid buffer containing at least n characters.
 * - n must be non-negative.
 * 
 * @return One past the index of the '\n' of the second network newline of the first pair in the buffer,
 * or -1 if no consecutive network newlines are found. 
 */
int find_header_end(const char *buf, int n);

/**
 * @brief Searches buf for the value of a specific header.
 * 
 * @param buf The buffer that contains the header.
 * @param name The header to search for.
 * @param name_size The length of the header key.
 * 
 * @note Preconditions:
 * - buf is null-terminated and contains a raw HTTP request string with header lines terminated by network newline (\r\n).
 * - name_size is the length of name.
 * 
 * @return heap-allocated null-terminated buffer value associated with the header, NULL if header could not be found 
 * or an error occured.
 */
char *parse_header(const char *buf, const char *name, int name_size);


/**
 * @brief Modifies HttpRequest request to contain the appropriate HTTP method, route, and version.
 * 
 * @param buf The buffer to search for the request metadata.
 * @param request Pointer to a struct to override to contain request metadata.
 * 
 * @note Preconditions:
 * - buf is null-terminated.
 * 
 * @return 0 if successfully parsed, -1 if an error occured or the data does not match accepted HTTP requests:
 * HTTP/1.1 and GET/POST/UPDATE/DELETE methods.
 * Modifies request->method, request->host, request->route, and request->version.
 */
int parse_request_line(const char *buf, HttpRequest *request);


/**
 * @brief Modifies HttpResponse response to contain the appropriate HTTP status code, reason, and version.
 * 
 * @param buf The buffer to search for the response metadata.
 * @param response Address of a struct to override to contain the response metadata.
 * 
 * @note Preconditions:
 * - buf is null-terminated.
 * 
 * @return 0 if successfully parsed, -1 if an error occured or the data does not match valid HTTP requests under HTTP/1.1.
 * Modifies response->version, reseponse->status_code, response->reason.
 */
int parse_response_line(const char *buf, HttpResponse *response);

#endif