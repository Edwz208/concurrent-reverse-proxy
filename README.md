# CSC209 C Systems Programming A3 Project (Socket)

## How to run?
Run `make` from the project root.
Then run `./src/backend/server.out HEALTHY` and `./src/client/simple_client.out`
The current demo sends the same backend response for all endpoints other than "/health" and "/admin?status="
`./src/backend_registry.out` will read from a configuration file to create a linked list of active servers
In the future, a launch file should be used to run all the servers listed in the configuration file (potentially using fork), along with state flags such as HEALTHY, UNHEALTHY, SLOW, or APPLICATION_FAILURE.
UNHEALTHY means to fail health checks, SLOW means to delay application route responses, and APPLICATION_FAILURE to send 5xx responses on every application-level route.
A program `./src/client/concurrent_client.c` should run many concurrent connections at once (> 3) to demonstrate that they don't block each other.

### Backend Registry
A static backend registry is read from a configuration file. Dynamic backend registry is out of scope.
Each backend registry has a maximum number of connections, as well as routes that it allows.
The reverse proxy routes requests into a backend that accepts the request while using load balancing algorithms.
Advanced load balancing algorithms are out of scope.
In the case that the backend registry does not find the route, a default response must be used.

### Request Protocol (Client -> Proxy & Proxy -> Server)
A subset of HTTP/1.1 
METHOD ROUTE HTTP/1.1\r\n
Host: <proxy/server IPv4 address>:<port>\r\n
Content-Length: (If body)\r\n
X-Request-ID: <request_id> (If there isn't the reverse proxy will create one)
Connection: close\r\n (later could keep same TCP connection across HTTP requests for Client -> Proxy)
\r\n
Body Text Here (Optional)\n

### Response Protocol (Server -> Proxy & Proxy -> Client)
A subset of HTTP/1.1
HTTP/1.1 <status_code> <reason>\r\n
Content-Length: <body_bytes>\r\n
X-Request-ID: <request_id>
Connection: close\r\n (could be Connection: keep-alive on C)
\r\n
Body Text Here\n
For the body text server may send JSON-like text e.g. `{status: ok}\n`

Demo implementation: Backend handles GET requests with an optional body 
Transfer-encoding: chunked is not implemented, just Content-Length when there's a body text

Clients can send multiple HTTP requests with the same TCP connection.
Maintaing a connection pool between the reverse proxy and backend servers is out of scope.
Reverse Proxy buffers the response from client and from server by waiting to send the header until the full header has been received, indicated by \r\n\r\n. Body text can be streamed immediately, and progress is kept track with Content-Length.


### Backpressure
If too many client connections are active beyond N concurrent connections, stop accepting new sockets or reject extra requests immediately with 503. This is a different scope from the select() backlog param.

### Active Health Checks
Connections that probe the backend. If N health check fails, the server is marked unhealthy until M successes.

### Passive Health Checks and Circuit Breakers
Once per requests timeouts, connection errors, and 5xx responses pass a certain threshold, circuit trips to open, waits for a cooldown timer, then enters half-open (let's X real (non-health) test requests through). If all the test requests succeed, then the circuit closes. Otherwise, it opens.

**Do not send a backend more requests if unhealthy OR open and up to X requests when half-open.**
When all backends are unhealthy/open/full, send a 503 directly from the proxy.

### Timeouts 
The following timeouts are utilized to improve latency:
- An overall timeout for a valid response from a server (including retr9es + backoff) so it doesn't just keep trying on more backends after retrying enough times.
- A per request timeout that indicates when an individual request / backend attempt fails when taking too long.
- When client never finishes their request during an interval, then close. 
- Idle timeout for keep alive connections, out of scope for now.
Make sure timeouts are non-blocking by using a variable to check timer.

### Retries
2 retries with exponential backoff + jitter.

### In-flight Requests and Graceful Draining
Graceful draining is required when a backend is marked unhealthy/open.
This means to stop sending new requests to the backend, and handling in-flight requests.
If response headers haven't been sent to the client yet then simply go to another backend if overall request timer has not expired. 
If response headers have already been sent to the client: 
- If the backend disconnects or resets, immediately send everything left in the buffer, close both server and client sockets, and log the failure.
- If the backend stalls without finishing, wait for the per request OR overall timeout to expire, send everything we have left in the buffer and close the client, log the failure.

### Observability
- Each event and error should be printed to `stdout`. In addition, request_ids should propagate through so events can have an associated client request.

### `select()` and the reverse proxy loop
Compute the select() timeout dynamically based on the next expiring timeout (next active health-check probe, circuit cooldown expiration, per-request timeout, overall request timeout, or stalled-client timeout). 
Make sure to recompute the max_fd and to update fd_set for new descriptors and closed descriptors.

## TODO:
- [] A program needs to be created to run as a launch file to create the different servers in the configuration file.
- src/client/concurrentclient.c has to be created to simulate many requests occuring at once.
- The reverse proxy loop in `src/main.c` must have a timeout system to have select() event loop run before the next timeout occurs, and incorporating passive/active health checks and loac balancing.
- Backend server for demo ideally handles different types of HTTP requests
