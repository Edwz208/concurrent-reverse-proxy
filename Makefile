FLAGS = -Wall -Werror -g

all : src/client/simple_client.out src/backend/server.out

src/client/simple_client.out : src/client/simple_client.o src/socket.o src/http_parser.o
	gcc ${FLAGS} -o $@ $^

src/backend/server.out : src/backend/server.o src/socket.o src/http_parser.o
	gcc ${FLAGS} -o $@ $^

src/backend_registry.o : src/backend_registry.c src/backend_registry.h
	gcc ${FLAGS} -c $< -o $@

src/client/simple_client.o : src/client/simple_client.c src/socket.h src/http_parser.h
	gcc ${FLAGS} -c $< -o $@

src/backend/server.o : src/backend/server.c src/socket.h src/http_parser.h src/backend/server.h
	gcc ${FLAGS} -c $< -o $@

%.o : %.c
	gcc ${FLAGS} -c $< -o $@

.PHONY: clean all
clean:
	rm -f src/client/simple_client.out src/backend/server.out src/*.o src/client/*.o src/backend/*.o