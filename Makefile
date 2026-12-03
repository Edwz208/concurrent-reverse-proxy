FLAGS = -Wall -Werror -g

all : src/client/simple_client.out src/backend/server.out src/backend_registry.out src/main.out

src/main.out : src/main.o src/backend_registry.o src/load_balancer.o src/socket.o src/http_parser.o
	gcc ${FLAGS} -o $@ $^


src/client/simple_client.out : src/client/simple_client.o src/socket.o src/http_parser.o
	gcc ${FLAGS} -o $@ $^

src/backend/server.out : src/backend/server.o src/socket.o src/http_parser.o
	gcc ${FLAGS} -o $@ $^

src/backend_registry.out : src/backend_registry.o src/http_parser.o

src/main.o : src/main.c src/backend_registry.h src/http.h
	gcc ${FLAGS} -c $< -o $@

src/backend_registry.o : src/backend_registry.c src/backend_registry.h src/http.h
	gcc ${FLAGS} -c $< -o $@

src/client/simple_client.o : src/client/simple_client.c src/socket.h src/http.h
	gcc ${FLAGS} -c $< -o $@

src/backend/server.o : src/backend/server.c src/socket.h src/http.h src/backend/server.h
	gcc ${FLAGS} -c $< -o $@

%.o : %.c
	gcc ${FLAGS} -c $< -o $@

.PHONY: clean all
clean:
	rm -f src/client/*.out src/backend/*.out src/*.out src/*.o src/client/*.o src/backend/*.o