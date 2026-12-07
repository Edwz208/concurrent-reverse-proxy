CC = gcc
CFLAGS = -Wall -Werror -g
DEPFLAGS = -MMD -MP

PROXY_OBJS = src/main.o \
             src/proxy_connection.o \
             src/backend_registry.o \
             src/load_balancer.o \
             src/health_check.o \
             src/validation_helpers.o \
             src/socket.o \
             src/http.o

CLIENT_OBJS = src/client/simple_client.o \
              src/socket.o \
              src/http.o

CONCURRENT_CLIENT_OBJS = src/client/concurrent_client.o \
                         src/socket.o \
                         src/http.o

BACKEND_OBJS = src/backend/server.o \
               src/backend_registry.o \
               src/validation_helpers.o \
               src/socket.o \
               src/http.o

TARGETS = src/main.out \
          src/backend/server.out \
          src/client/simple_client.out \
          src/client/concurrent_client.out

OBJS = $(sort $(PROXY_OBJS) $(CLIENT_OBJS) $(CONCURRENT_CLIENT_OBJS) $(BACKEND_OBJS))
DEPS = $(OBJS:.o=.d)

.PHONY: all clean

all: $(TARGETS)

src/main.out: $(PROXY_OBJS)
	$(CC) $(CFLAGS) -o $@ $^

src/backend/server.out: $(BACKEND_OBJS)
	$(CC) $(CFLAGS) -o $@ $^

src/client/simple_client.out: $(CLIENT_OBJS)
	$(CC) $(CFLAGS) -o $@ $^

src/client/concurrent_client.out: $(CONCURRENT_CLIENT_OBJS)
	$(CC) $(CFLAGS) -o $@ $^

%.o: %.c
	$(CC) $(CFLAGS) $(DEPFLAGS) -c $< -o $@

-include $(DEPS)

clean:
	rm -f $(TARGETS) $(OBJS) $(DEPS)