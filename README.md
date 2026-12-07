# CSC209 C Systems Programming A3 Project (Socket)

A concurrent HTTP/1.1 reverse proxy implemented in C using non-blocking sockets and a single-threaded `select()` event loop.

## How to run?
Run `make clean && make` from the project root.
Then run `./src/backend/server.out config/backends.conf`, `./src/main.out`, and `./src/client/concurrent_client.out` (or `./src/client/simple_client.out 127.0.0.1 8080`).
The current demo sends the same backend response for all endpoints other than `/health` and `/admin?status=`.
`./src/backend/server.out config/backends.conf` reads from the configuration file and forks a server process for each backend listed, along with state flags `HEALTHY`, `UNHEALTHY`, `SLOW`, or `APPLICATION_FAILURE`.
`UNHEALTHY` means to fail health checks, `SLOW` means to delay application route responses, and `APPLICATION_FAILURE` to send 5xx responses on every application-level route.
`./src/client/concurrent_client.out` runs multiple concurrent connections at once (> 3) to demonstrate that they don't block each other.

### Backend Registry
A static backend registry is read from a configuration file (`config/backends.conf`). Dynamic backend registry is out of scope.
Each backend entry has a maximum number of connections, as well as routes that it allows.
The reverse proxy routes requests into a backend that accepts the request while using round-robin load balancing.
Advanced load balancing algorithms are out of scope.
In the case that the backend registry does not find the route, a default response (`404 Not Found`) is used.

### Request Protocol (Client -> Proxy & Proxy -> Server)
A subset of HTTP/1.1:
```text
METHOD ROUTE HTTP/1.1\r\n
Host: <proxy/server IPv4 address>:<port>\r\n
Content-Length: <body_bytes>\r\n    (if body present)
X-Request-ID: <request_id> (If there isn't one, the reverse proxy will create one)\r\n
Connection: keep-alive or close\r\n (Client -> Proxy supports keeping the same TCP connection across HTTP requests)
\r\n
Body Text Here (Optional)\n
```

### Response Protocol (Server -> Proxy & Proxy -> Client)
A subset of HTTP/1.1:
```text
HTTP/1.1 <status_code> <reason>\r\n
Content-Length: <body_bytes>\r\n
X-Request-ID: <request_id>\r\n
Connection: keep-alive or close\r\n
\r\n
Body Text Here\n
```
For the body text, servers may send JSON-like text e.g. `{status: ok}\n`.

Demo implementation: Backend handles GET requests with an optional body.
`Transfer-Encoding: chunked` is not implemented, just `Content-Length` when there's body text.

Clients can send multiple HTTP requests with the same TCP connection (`Connection: keep-alive`).
Maintaining a connection pool between the reverse proxy and backend servers is out of scope.
Reverse Proxy buffers the response from client and from server by waiting to send the header until the full header has been received, indicated by `\r\n\r\n`. Body text can be streamed immediately, and progress is kept track with `Content-Length`.

### Backpressure
If too many client connections are active beyond `N` concurrent connections (`MAX_CLIENTS = 128`), extra requests are rejected immediately with `503 Service Unavailable`. This is a different scope from the `listen()` backlog param.

### Active Health Checks
Connections that probe the backend's `/health` endpoint. If `N` (`3`) health checks fail, the server is marked `UNHEALTHY` until `M` (`2`) consecutive successes.

### Passive Health Checks and Circuit Breakers
Once per-request timeouts, connection errors, and 5xx responses pass a certain threshold (`5`), the circuit trips to `OPEN`, waits for a cooldown timer (`10s`), then enters `HALF_OPEN` (lets `X` (`2`) real non-health test requests through). If all the test requests succeed, then the circuit closes. Otherwise, it opens again.

**Do not send a backend more requests if `UNHEALTHY` OR `OPEN`, and up to `X` requests when `HALF_OPEN`.**
When all matching backends are unhealthy/open/full, send a `503` directly from the proxy.

### Timeouts
The following timeouts are utilized to improve latency:
- An overall timeout (`10s`) for a valid response from a server (including retries + backoff) so it doesn't just keep trying on more backends after retrying enough times.
- A per-request timeout (`4s`) that indicates when an individual request / backend attempt fails when taking too long.
- When a client never finishes their request during an interval (`10s`), send `408 Request Timeout` and close.
- Idle keep-alive connections time out and close cleanly after `15s` of inactivity (without sending a `408`).
All timeouts are non-blocking using monotonic timer variables.

### Retries
Up to 2 retries with exponential backoff (`200ms`, `400ms`) + jitter (`0–100ms`), bounded by the overall request timeout.

### In-flight Requests and Graceful Draining
Graceful draining is used when a backend is marked `UNHEALTHY` or `OPEN`.
This means to stop sending new requests to the backend, and handle in-flight requests:
- If response headers haven't been sent to the client yet, fail over to another backend if the overall request timer has not expired.
- If response headers have already been sent to the client:
  - If the backend disconnects or resets, immediately send everything left in the buffer, close both server and client sockets, and log the failure.
  - If the backend stalls without finishing, wait for the per-request OR overall timeout to expire, send everything left in the buffer, close the client, and log the failure.

### Observability
- Each event and error is printed to `stdout`. In addition, `X-Request-ID` propagates through so events have an associated client request (`[Request <id>]`).

### `select()` and the Reverse Proxy Loop
Computes the `select()` timeout dynamically based on the next expiring timeout (next active health-check probe, circuit cooldown expiration, per-request timeout, overall request timeout, retry timer, or stalled-client timeout).
Recomputes `maxfd` and updates `fd_set` for new descriptors and closed descriptors each iteration.

### Failure Cases Handled
1. **Unexpected client or backend disconnects**: `read() <= 0` and `write() <= 0` are checked across `proxy_connection.c`, `health_check.c`, `server.c`, and `concurrent_client.c`, with `signal(SIGPIPE, SIG_IGN)` enabled so writing to a closed peer never kills the proxy or backend. Sockets are closed, connection counters are decremented.
2. **Partial reads and writes**: Every `read()` and `write()`/`send()` tracks byte offsets (`request_sent`, `response_sent`, `req_len_sent`, `resp_len`) across `select()` iterations (and `send_all()` in `server.c`), handling `EAGAIN`/`EWOULDBLOCK`/`EINTR` without blocking or losing data.
3. **Connection refused & stalled/slow backends**: Non-blocking `connect()` checks both immediate errors and asynchronous `getsockopt(..., SO_ERROR, ...)` completion. Refused connections and `4s` per-attempt timeouts record passive failures, schedule non-blocking retries/failover, trip circuit breakers, and return `503`/`504` when exhausted.
4. **Malformed input**: Invalid HTTP request lines, missing `Host`, invalid `Content-Length`, or invalid `X-Request-ID` return `400 Bad Request`; oversized bodies return `413 Content Too Large`; malformed backend responses return `502 Bad Gateway`; invalid `/admin?status=` updates return `422`; malformed `config/backends.conf` entries free allocated memory and exit cleanly.

### Contribution Guideline
Function docstrings for interface purposes must be placed in header files using Doxygen documentation style (look at `src/http.h` for an example).
In `*.c` files, comments should be added for documentation and clarifications of implementation decisions.
Split up into helpers and use constants whenever possible.

**Check out [TODO.md](TODO.md) for tasks and update changelog when necessary.**
