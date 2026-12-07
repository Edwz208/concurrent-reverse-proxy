#ifndef HTTP_H
#define HTTP_H

#define STR_HELPER(x) #x
#define STR(x) STR_HELPER(x)
#define HTTP_METHOD_SIZE 16
#define HTTP_ROUTE_SIZE 256
#define HTTP_VERSION_SIZE 16
#define HTTP_HOST_SIZE 256
#define HTTP_REASON_SIZE 64

#define METHOD_LENGTH 15
#define ROUTE_LENGTH 255
#define VERSION_LENGTH 15
#define HOST_LENGTH 255
#define REASON_LENGTH 63

typedef struct {
    char method[HTTP_METHOD_SIZE];
    char route[HTTP_ROUTE_SIZE];
    char version[HTTP_VERSION_SIZE];
    char host[HTTP_HOST_SIZE];
    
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
 * @return One past the index of the '\n' of the second network newline of the first pair in the
 * buffer, or -1 if no consecutive network newlines are found.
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
 * - buf is null-terminated and contains a raw HTTP request string with header lines terminated by
 * network newline (\r\n).
 * - name_size is the length of name.
 *
 * @return heap-allocated null-terminated buffer value associated with the header, NULL if header
 * could not be found or an error occured.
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
 * @return 0 if successfully parsed, -1 if an error occured or the data does not match accepted HTTP
 * requests: HTTP/1.1 and GET/POST/UPDATE/DELETE methods. Modifies request->method, request->host,
 * request->route, and request->version.
 */
int parse_request_line(const char *buf, HttpRequest *request);

/**
 * @brief Modifies HttpResponse response to contain the appropriate HTTP status code, reason, and
 * version.
 *
 * @param buf The buffer to search for the response metadata.
 * @param response Address of a struct to override to contain the response metadata.
 *
 * @note Preconditions:
 * - buf is null-terminated.
 *
 * @return 0 if successfully parsed, -1 if an error occured or the data does not match valid HTTP
 * requests under HTTP/1.1. Modifies response->version, reseponse->status_code, response->reason.
 */
int parse_response_line(const char *buf, HttpResponse *response);

#define HTTP_REQUEST_ID_SIZE 64

/**
 * @brief Preserves an existing request ID or inserts a generated ID.
 *
 * @param buf The HTTP request buffer.
 * @param buf_len Pointer to the current buffer length.
 * @param capacity The total capacity of the buffer.
 * @param header_end The index immediately after the HTTP header.
 * @param request_id Buffer containing the generated or existing request ID.
 *
 * @note Preconditions:
 * - buf must be null-terminated.
 * - request_id must have HTTP_REQUEST_ID_SIZE bytes.
 *
 * @return 0 on success, or -1 if the request ID is invalid
 * or the buffer has insufficient space.
 */
int http_set_request_id(char *buf, int *buf_len, int capacity, int header_end, char *request_id);

/**
 * @brief Replaces existing response request ID headers with the given ID.
 *
 * @param buf The HTTP response buffer.
 * @param buf_len Pointer to the current buffer length.
 * @param capacity The total capacity of the buffer.
 * @param header_end The index immediately after the HTTP header.
 * @param request_id The request ID to insert.
 *
 * @note Preconditions:
 * - buf must be null-terminated.
 * - header_end must identify a complete HTTP header.
 * - request_id must be a valid null-terminated string.
 *
 * @return 0 on success, or -1 if an error occurs
 * or the buffer has insufficient space.
 */
int http_replace_request_id(char *buf, int *buf_len, int capacity, int header_end,
                            const char *request_id);

/**
 * @brief Replaces existing Connection headers in an HTTP response with the given value.
 *
 * @param buf The HTTP response buffer.
 * @param buf_len Pointer to the current buffer length.
 * @param capacity The total capacity of the buffer.
 * @param header_end The index immediately after the HTTP header.
 * @param value The Connection header value (e.g. "keep-alive" or "close").
 *
 * @return 0 on success, or -1 if an error occurs or the buffer has insufficient space.
 */
int http_replace_connection_header(char *buf, int *buf_len, int capacity, int header_end,
                                   const char *value);
#endif