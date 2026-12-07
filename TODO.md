
## TODO:

1. [x] Implement the `select()` event loop in `src/main.c`.

2. [x] Implement `src/load_balancer.h` and `src/load_balancer.c` with a load-balancing algorithm over backends from `backend_registry.c` that match the request route and can accept connections.
   - [x] Implement round-robin backend selection.
   - [x] Check backend health, circuit state, and connection capacity.
   - [x] Implement route-specific backend selection.

3. [x] Return a default response when no route matches, and return `503 Service Unavailable` (with `X-Request-ID` and accurate `Content-Length`) when matching backends exist but none are available.
   - [x] Implement 503 error responses.
   - [x] Implement default responses for unmatched routes.

4. [x] Enforce client connection backpressure (`N` concurrent active client cap).
   - Currently limited to 128 active client connections.
   - Excess connections receive an immediate `503 Service Unavailable` response (with `X-Request-ID` and `Content-Length`) and are closed.
   - Dedicated capacity testing is pending.

5. [X] Propagate incoming `X-Request-ID` headers or generate a new one if missing, forward it through requests/responses, and log events and errors with `X-Request-ID` to `stdout`.
   - [x] Preserve incoming request IDs.
   - [x] Generate request IDs when missing.
   - [x] Forward request IDs through requests and responses.
   - [x] Include request IDs in proxy-generated error responses.
   - [x] Implement request completion logging.
   - [X] Ensure all future health-check, retry, and error events are logged consistently.

6. [X] Implement active health checks in `src/health_check.c` (probe `/health`; mark `UNHEALTHY` after `N` consecutive failures until `M` consecutive successes).

7. [X] Implement passive health checks and circuit breaker state transitions (`CLOSED` -> `OPEN` after failure threshold on per-request timeouts, connection errors, or `5xx`; cooldown -> `HALF-OPEN` allowing up to `X` real non-health test requests -> `CLOSED` if all succeed or back to `OPEN` on failure).

8. [x] Enforce routing rules so normal requests are not sent to `UNHEALTHY` or `OPEN` backends, and up to `X` test requests are allowed when `HALF-OPEN`.
   - [x] Exclude unhealthy, draining, open, and full backends.
   - [x] Implement half-open test requests.

9. [x] Implement per-request (single attempt) timeouts and overall request timeouts (including retries and backoff) without blocking the `select()` loop.
   - [x] Implement non-blocking deadline checks.
   - [x] Implement client request and gateway timeout responses.
   - [x] Separate per-attempt and overall request deadlines.
   - [x] Integrate retry and backoff timers.
   - [x] Compute dynamic select() timeouts.

10. [x] Implement bounded retries (up to `2` retries with exponential backoff + jitter) using non-blocking timer checks in the `select()` loop, determined by both retry count and the overall request timeout.

11. [x] Implement graceful draining / in-flight handling when a backend becomes `UNHEALTHY` or `OPEN`: stop new requests to that backend; if client response headers are not yet sent and the overall timer has not expired, fail over to another backend; if headers were already sent, flush remaining buffered bytes, close sockets (immediately on disconnect/reset, or after timeout on stall), and log the failure.

13. [X] Create a launcher program/script to start the backend servers defined in `config/backends.conf` with their status modes (`HEALTHY`, `SLOW`, `UNHEALTHY`, `APPLICATION_FAILURE`) which should be read from the config file.

14. [ ] Implement `src/client/concurrent_client.c` to open `> 3` overlapping concurrent client connections and demonstrate non-blocking behavior.
    - [X] Implement the dedicated concurrent client program.
    - [ ] Test overlapping requests against slow backends.

## Changelog

### December 6, 2026 - Concurrent Reverse Proxy (Zach)

#### Implementation

- Implemented a select()-based event loop for concurrent client and backend connections.
- Implemented non-blocking socket operations and connection establishment.
- Added a connection state machine for request reception, backend connection, request forwarding, response reception, and response forwarding.
- Added partial read and write handling.
- Implemented round-robin backend selection.
- Added global client and per-backend connection limits.
- Implemented proxy-generated HTTP error responses.
- Added non-blocking request deadline checks.
- Implemented X-Request-ID generation and propagation.
- Added request completion logging containing the request ID, method, route, selected backend, status code, and elapsed time.
- Adjusted backend connection handling and increased the backend listening backlog.

#### Design Assumptions and Limitations

- The proxy listens on port 8080.
- The listening backlog is 32.
- The maximum number of active client connections is 128.
- Request and response buffers are 8192 bytes each.
- A request must fit in the request buffer, including its headers and body.
- Responses can be forwarded incrementally after a complete response header is received.
- The current request deadline is 10 seconds.
- Proxy-generated error responses receive a separate bounded write deadline.
- The select() loop currently uses a fixed one-second timeout.
- Backend addresses must be numeric IPv4 addresses.
- Backend configuration is loaded at startup.
- All application routes currently share the same backend pool.
- Only healthy backends with closed circuits and available connection capacity are eligible for selection.
- Each client connection currently handles one HTTP request.
- HTTP keep-alive, chunked transfer encoding, and request pipelining are not supported.
- Backend responses currently rely on connection closure to indicate completion; complete Content-Length validation remains pending.
- Generated request IDs use a process-local incrementing counter.
- Duplicate incoming request ID headers are not currently rejected.
- Active health checks, circuit transitions, retries, and graceful failover remain pending.

#### Preliminary Testing

Before refactoring:

- Verified successful HTTP 200 responses through the proxy.
- Tested 12 concurrent curl requests successfully.
- Verified generated and client-provided request IDs.
- Verified request ID propagation in proxy-generated 503 responses.
- Verified 503 responses when all backend processes were stopped.
- Observed round-robin backend selection and request completion logs.

### December 6, 2026 - Refactoring and Build Improvements (Zach)

#### Code Organization

- Reduced main.c to server initialization and the select() event loop.
- Created proxy_connection.c and proxy_connection.h for connection management and state machine helpers.
- Created http.c for request ID and HTTP header manipulation.
- Moved set_nonblocking() into socket.c and socket.h.
- Preserved the existing HTTP parser and backend registry modules.
- Added Doxygen documentation for new interfaces and internal helpers.

#### Formatting and Build

- Applied K&R-style brace formatting to modified source files.
- Added a shared .clang-format configuration.
- Updated the Makefile to compile and link the new modules.
- Removed the unused standalone backend_registry.out build target.
- Added automatic header dependency tracking using -MMD and -MP.
- Updated make clean and .gitignore to handle generated dependency files.

#### Verification

- Successfully compiled the refactored project with -Wall and -Werror.
- Verified that the new modules compile and link correctly.
- Verified that all 12 concurrent curl requests returned HTTP 200.
- Verified correct request ID propagation across concurrent requests.
- Observed request distribution across the three configured backends.
- Verified HTTP 503 responses when backend processes were stopped.
- Verified custom and generated request IDs in 503 responses.
- Verified HTTP 408 for an incomplete client request after 10.03 seconds.
- Verified request completion logging for HTTP 200, 503, and 408.
- Verified that git diff --check reported no whitespace errors.

Dedicated slow-backend, backend timeout, and connection-capacity
testing remain pending.

### December 6, 2026 - Backend Launcher, Concurrent Client, Active/Passive Health Checks, & Circuit Breaker (Edwin)

#### Implementation
- Updated `src/backend/server.c` to use fork() to create a process for each backend in `config/backends.conf`.
- Added `src/client/concurrent_client.c` using `select()` to run multiple overlapping concurrent client connections with staggered send delays for demoing non-blocking.
- Added `connect_nonblocking()` which is used by health checks to actively send requests without blocking.
Note that this uses getsockopt() and O_NONBLOCK, solution provided by Google Gemini.
- Implemented active health checks in `src/health_check.c` and `src/health_check.h` to probe `/health` non-blockingly and transition backends between `UNHEALTHY` and `HEALTHY` based on consecutive failure/success thresholds.
- Implemented passive health checks and circuit breaker state transitions in `src/health_check.c` for modifying circuit state.
- Added `src/constants.h` for shared proxy and buffer constants.
- Added per-backend `routes=` parsing in `src/backend_registry.c` and `config/backends.conf`, route-aware round-robin selection in `src/load_balancer.c`, and a default `404 Not Found` response in `src/proxy_connection.c` for unmatched routes.
- Updated `proxy_accept_client` in `src/proxy_connection.c` to return an immediate `503 Service Unavailable`.
- Added client-to-proxy HTTP/1.1 `Connection: keep-alive` support in proxy.
- Implemented separate per-attempt and overall request deadlines, dynamic `select()` timeout calculation, non-blocking retries (`RETRY_WAIT`, up to 2 retries with exponential backoff + jitter), and graceful draining.