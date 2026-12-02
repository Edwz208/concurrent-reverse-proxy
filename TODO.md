## TODO:
1. [ ] Implement the `select()` event loop in `src/main.c`.
2. [ ] Implement `src/load_balancer.h` and `src/load_balancer.c` with a load-balancing algorithm over backends from `backend_registry.c` that match the request route and can accept connections.
3. [ ] Return a default response when no route matches, and return `503 Service Unavailable` (with `X-Request-ID` and accurate `Content-Length`) when matching backends exist but none are available.
4. [ ] Enforce client connection backpressure (`N` concurrent active client cap).
5. [ ] Propagate incoming `X-Request-ID` headers or generate a new one if missing, forward it through requests/responses, and log events and errors with `X-Request-ID` to `stdout` (`src/http_parser.c`)
6. [ ] Implement active health checks in `src/health_check.c` (probe `/health`; mark `UNHEALTHY` after `N` consecutive failures until `M` consecutive successes).
7. [ ] Implement passive health checks and circuit breaker state transitions (`CLOSED` -> `OPEN` after failure threshold on per-request timeouts, connection errors, or `5xx`; cooldown -> `HALF-OPEN` allowing up to `X` real non-health test requests -> `CLOSED` if all succeed or back to `OPEN` on failure).
8. [ ] Enforce routing rules so normal requests are not sent to `UNHEALTHY` or `OPEN` backends, and up to `X` test requests are allowed when `HALF-OPEN`.
9. [ ] Implement per-request (single attempt) timeouts and overall request timeouts (including retries and backoff) without blocking the `select()` loop.
10. [ ] Implement bounded retries (up to `2` retries with exponential backoff + jitter) using non-blocking timer checks in the `select()` loop, determined by both retry count and the overall request timeout.
11. [ ] Implement graceful draining / in-flight handling when a backend becomes `UNHEALTHY` or `OPEN`: stop new requests to that backend; if client response headers are not yet sent and the overall timer has not expired, fail over to another backend; if headers were already sent, flush remaining buffered bytes, close sockets (immediately on disconnect/reset, or after timeout on stall), and log the failure.
13. [ ] Create a launcher program/script to start the backend servers defined in `config/backends.conf` with their status modes (`HEALTHY`, `SLOW`, `UNHEALTHY`, `APPLICATION_FAILURE`) which should be read from the config file.
14. [ ] Implement `src/client/concurrent_client.c` to open `> 3` overlapping concurrent client connections and demonstrate non-blocking behavior.

Changelog:
Anything changed to the TODO list or logging when something has been completed.