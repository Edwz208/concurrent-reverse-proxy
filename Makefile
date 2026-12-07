CC = gcc
CFLAGS = -Wall -Werror -g
DEPFLAGS = -MMD -MP

PROXY_OBJS = src/main.o \
             src/proxy_connection.o \
             src/backend_registry.o \
             src/load_balancer.o \
             src/socket.o \
             src/http_parser.o \
             src/http.o

CLIENT_OBJS = src/client/simple_client.o \
              src/socket.o \
              src/http_parser.o

BACKEND_OBJS = src/backend/server.o \
               src/socket.o \
               src/http_parser.o

OBJS = $(sort $(PROXY_OBJS) $(CLIENT_OBJS) $(BACKEND_OBJS))
DEPS = $(OBJS:.o=.d)

.PHONY: all clean

all: src/client/simple_client.out \
     src/backend/server.out \
     src/main.out

src/main.out: $(PROXY_OBJS)
	$(CC) $(CFLAGS) -o $@ $^

src/client/simple_client.out: $(CLIENT_OBJS)
	$(CC) $(CFLAGS) -o $@ $^

src/backend/server.out: $(BACKEND_OBJS)
	$(CC) $(CFLAGS) -o $@ $^

%.o: %.c
	$(CC) $(CFLAGS) $(DEPFLAGS) -c $< -o $@

-include $(DEPS)

clean:
	rm -f src/*.out src/*.o src/*.d
	rm -f src/client/*.out src/client/*.o src/client/*.d
	rm -f src/backend/*.out src/backend/*.o src/backend/*.d