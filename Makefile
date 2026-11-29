FLAGS = -Wall -Werror -g

all : src/client/simple_client.out src/backend/server.out

src/client/simple_client.out : src/client/simple_client.o src/socket.c
	gcc ${FLAGS} -o $@ $^

src/backend/server.out : src/backend/server.o src/socket.c
	gcc ${FLAGS} -o $@ $^

src/client/simple_client.o : src/client/simple_client.c src/socket.h
	gcc ${FLAGS} -c $< -o $@

src/backend/server.o : src/backend/server.c src/socket.h
	gcc ${FLAGS} -c $< -o $@

%.o : %.c
	gcc ${FLAGS} -c $<

.PHONY: clean all
clean:
	rm -f src/client/simple_client.out srsc/server/server.out *.o