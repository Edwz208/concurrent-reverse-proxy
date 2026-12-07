
# CSC209 C Systems Programming A3 Project (Socket)

## Overview

A concurrent HTTP reverse proxy implemented in C using non-blocking sockets and a select()-based event loop.

The proxy accepts client requests, selects an available backend using round-robin scheduling, forwards requests and responses, and records request information using request IDs.

See TODO.md for implementation progress and known limitations.

## How to Run

### 1. Build the Project

Run the following commands from the project root:

```bash
make clean
make
```

The build produces:

- `src/main.out` - Reverse proxy
- `src/backend/server.out` - Backend server
- `src/client/simple_client.out` - Simple client

The Makefile automatically tracks header dependencies.

### 2. Start the Backend Servers

From the project root, run:

```bash
./src/backend/server.out HEALTHY 8001 &
./src/backend/server.out HEALTHY 8002 &
./src/backend/server.out HEALTHY 8003 &
```

The ports must match the backend configuration in:

```text
config/backends.conf
```

Supported backend modes:

| Mode | Description |
| --- | --- |
| HEALTHY | Normal backend responses |
| SLOW | Delayed application responses |
| UNHEALTHY | Failed health checks |
| APPLICATION_FAILURE | Application-level 5xx responses |

The current demo sends the same backend response for all endpoints other than `/health` and `/admin?status=`.

Automatic backend launching is planned but not yet implemented.

### 3. Start the Reverse Proxy

In a separate terminal, run:

```bash
./src/main.out
```

The proxy listens on port 8080.

Keep this terminal open to observe request logs.

### 4. Send a Request

In another terminal:

```bash
curl -i http://127.0.0.1:8080/
```

With healthy backends running, the expected response is HTTP 200 with an X-Request-ID header.

## Testing

### Generated Request ID

```bash
curl -i http://127.0.0.1:8080/
```

The proxy generates an X-Request-ID when the client does not provide one.

### Custom Request ID

```bash
curl -i \
    -H "X-Request-ID: test-12345" \
    http://127.0.0.1:8080/
```

The response should contain:

```text
X-Request-ID: test-12345
```

### Concurrent Requests

Run the following using Bash or Zsh:

```bash
for i in {1..12}; do
    curl -sS --max-time 15 \
        -D - -o /dev/null \
        -H "X-Request-ID: concurrent-$i" \
        http://127.0.0.1:8080/ \
        > /tmp/request-$i.log &
done

wait

grep -Ei 'HTTP/|X-Request-ID:' \
    /tmp/request-{1..12}.log
```

With healthy backends, all requests should return HTTP 200 with their corresponding request IDs.

The proxy terminal should also display backend selection and request completion logs.

This is a preliminary concurrency test. Slow-backend testing and the dedicated concurrent client program are still required to demonstrate overlapping non-blocking requests.

### Service Unavailable

Stop the backend processes started for this test while keeping the proxy running.

Then run:

```bash
curl -i --max-time 15 \
    -H "X-Request-ID: error-test-001" \
    http://127.0.0.1:8080/
```

The expected response is:

```text
HTTP/1.1 503 Service Unavailable
X-Request-ID: error-test-001
Content-Length: 0
Connection: close
```

Restart the backend servers before continuing normal testing.

### Request Logging

The proxy logs request information to stdout.

Example:

```text
[Request test-12345] method=GET route=/ backend=127.0.0.1:8001 status=200 duration=0.85ms
```

The selected backend and duration will vary.

## Project Structure

```text
src/
├── main.c
├── proxy_connection.c
├── proxy_connection.h
├── http.c
├── http.h
├── http_parser.c
├── socket.c
├── socket.h
├── backend_registry.c
├── backend_registry.h
├── load_balancer.c
├── load_balancer.h
├── health_check.c
├── backend/
│   ├── server.c
│   └── server.h
└── client/
    ├── simple_client.c
    └── concurrent_client.c
```

### Module Responsibilities

| Module | Responsibility |
| --- | --- |
| main.c | Initialization and select() event loop |
| proxy_connection.c/h | Connection management, state machine, forwarding, deadlines, and logging |
| http.c | Request ID and HTTP header manipulation |
| http_parser.c | HTTP parsing |
| http.h | HTTP structures and interfaces |
| socket.c/h | Socket creation and utility functions |
| backend_registry.c/h | Backend configuration and registry |
| load_balancer.c/h | Round-robin backend selection |
| health_check.c | Planned active health checks |

## Current Implementation

### Configuration

| Parameter | Value |
| --- | --- |
| Proxy port | 8080 |
| Listening backlog | 32 |
| Maximum active clients | 128 |
| Request buffer size | 8192 bytes |
| Response buffer size | 8192 bytes |
| Request deadline | 10 seconds |
| select() timeout | 1 second |
| Load balancing | Round-robin |

### Backend Registry

A static backend registry is read from a configuration file at startup.

Each backend has a maximum connection capacity, health status, and circuit breaker state.

The current implementation selects backends that:

- Are marked HEALTHY.
- Have a CLOSED circuit.
- Have not reached their connection limit.

Route-specific backend selection is planned but not yet implemented. All routes currently share the same backend pool.

Dynamic backend registration and advanced load balancing algorithms are out of scope.

### Connection State Machine

Each active connection progresses through the following states:

1. READING_REQUEST
2. CONNECTING_BACKEND
3. SENDING_REQUEST
4. READING_RESPONSE
5. SENDING_RESPONSE

The proxy uses non-blocking socket operations and select() to determine when each connection is ready.

Partial reads and writes are tracked across event loop iterations.

### Request Protocol (Client -> Proxy & Proxy -> Server)

A subset of HTTP/1.1:

```text
METHOD ROUTE HTTP/1.1\r\n
Host: <proxy/server IPv4 address>:<port>\r\n
Content-Length: <body_bytes>\r\n
X-Request-ID: <request_id>\r\n
Connection: close\r\n
\r\n
Optional body
```

Content-Length is required when a request contains a body.

If X-Request-ID is missing, the proxy generates one.

The current implementation buffers a complete request before forwarding it to a backend.

### Response Protocol (Server -> Proxy & Proxy -> Client)

A subset of HTTP/1.1:

```text
HTTP/1.1 <status_code> <reason>\r\n
Content-Length: <body_bytes>\r\n
X-Request-ID: <request_id>\r\n
Connection: close\r\n
\r\n
Optional body
```

The proxy waits until the complete response header is received before forwarding it.

Response data can then be forwarded incrementally.

The current implementation relies on backend connection closure to determine response completion.

### Backpressure

The proxy limits the number of active client connections to 128.

Connections exceeding this limit are closed immediately.

This limit is separate from the listening socket backlog.

Per-backend connection limits are also enforced during backend selection.

### Error Handling

The proxy can generate HTTP error responses for invalid requests, oversized requests, unavailable backends, backend communication failures, and expired deadlines.

Proxy-generated error responses include X-Request-ID, Content-Length, and Connection headers.

### Current Limitations

- One HTTP request per client connection.
- No HTTP keep-alive or request pipelining.
- No chunked transfer encoding.
- Numeric IPv4 backend addresses only.
- Requests must fit within the configured request buffer.
- Complete response Content-Length validation is pending.
- Request IDs generated by the proxy are process-local.
- Duplicate incoming request ID validation is pending.
- Active health checks, retries, circuit transitions, and graceful failover are not yet implemented.

Maintaining a connection pool between the reverse proxy and backend servers is out of scope.

## Planned Features

### Route-Based Backend Selection

Each backend should define the routes it accepts.

The proxy should select an available backend matching the request route.

If no route matches, a default response must be returned.

### Active Health Checks

Connections probe the backend's /health endpoint.

After N consecutive failures, a backend is marked unhealthy until M consecutive successful probes occur.

### Passive Health Checks and Circuit Breakers

Per-request timeouts, connection errors, and 5xx responses contribute to a failure threshold.

The circuit breaker should transition between:

- CLOSED
- OPEN
- HALF-OPEN

After the cooldown period, up to X real non-health test requests are allowed.

Successful test requests close the circuit. Failed test requests reopen it.

Normal requests must not be sent to unhealthy or open backends.

When all matching backends are unavailable, the proxy should return 503.

### Timeouts

The intended timeout model includes:

- An overall request timeout covering retries and backoff.
- A per-attempt backend timeout.
- A stalled-client request timeout.

Timeout checks must remain non-blocking.

Idle timeouts for keep-alive connections are currently out of scope.

### Retries

Up to two retries with exponential backoff and jitter.

Retries must respect the overall request deadline and must not block the event loop.

### In-flight Requests and Graceful Draining

When a backend becomes unhealthy or its circuit opens:

- Stop assigning new requests to that backend.
- If response headers have not been sent, attempt failover within the overall request deadline.
- If response headers have already been sent, flush remaining buffered data where possible, close the associated connections, and log the failure.
- Handle disconnected, reset, and stalled backend connections appropriately.

### Observability

All request-related events and errors should be logged to stdout with their associated request IDs.

Logging should also cover future health checks, retries, circuit transitions, and failover events.

### Dynamic select() Timeout

The select() timeout should eventually be calculated using the next expiring timer:

- Active health-check probe.
- Circuit cooldown expiration.
- Per-attempt timeout.
- Overall request timeout.
- Retry timer.
- Stalled-client timeout.

The event loop must recompute maxfd and update descriptor sets as connections change.

## Contribution Guidelines

- Use K&R-style brace formatting.
- Use four spaces for indentation.
- Follow the shared .clang-format configuration.
- Place public interface documentation in header files using Doxygen style.
- Document internal helpers and implementation decisions in source files.
- Split large functions into focused helpers.
- Use named constants where appropriate.
- Update TODO.md and the changelog when completing tasks.
- Compile and test changes before submitting them for review.

To format modified source files:

```bash
clang-format -i src/main.c \
    src/proxy_connection.c \
    src/proxy_connection.h \
    src/http.c src/http.h
```

Do not commit generated .o, .d, or .out files.

See TODO.md for task progress and implementation history.
