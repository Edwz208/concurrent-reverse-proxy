# concurrent-reverse-proxy
CSC209 C Systems Programming Project

## How to run?
Run make from the project root.
Then run `./src/backend/server.out HEALTHY` and `./src/client/simple_client.out`
The current demo sends the same backend response for all endpoints other than "/health" and "/admin?status="
`./src/backend_registry.out` will read from a configuration file to create a linked list of active servers

## What's next?
- A program needs to be created to run as a launch file to create the different servers in the configuration file.
- src/client/concurrentclient.c has to be created to simulate many requests occuring at once.
- The reverse proxy loop in `src/main.c` must have a timeout system to have select() event loop run before the next timeout occurs, and incorporating passive/active health checks and loac balancing.
- Backend server for demo ideally handles different types of HTTP requests

Features missing: passive/active health checks, circuit breaker with half-open test calls, load balancing algorithms, retry with exponential backoff and jitter and max retries, structued logs to stdout and request_ids to propagate through each request, dynamic adding and removing of backends, maintaining a pool of socket connections between reverse proxy and servers, route based routing of backend, and graceful draining of a backend that has been killed or marked unhealthy (stop sending more requests).

There's more concrete implementation details that need to be figured out as well.


