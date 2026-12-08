#ifndef CONSTANTS_H
#define CONSTANTS_H

#define PROXY_HOST "127.0.0.1"
#define PROXY_PORT 8080

#define REQ_BUF_SIZE 2048
#define RESP_BUF_SIZE 4096

/**
 * @brief Returns the current monotonic clock time in milliseconds.
 *
 * @return Milliseconds from CLOCK_MONOTONIC.
 */
long long now_ms(void);

#endif