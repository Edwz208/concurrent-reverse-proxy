FLAGS = -Wall -Werror -g

all : src/client/simple_client.out

src/client/simple_client.out : src/client/simple_client.o src/socket.c
	gcc ${FLAGS} -o $@ $^

src/client/simple_client.o : src/client/simple_client.c src/socket.h
	gcc ${FLAGS} -c $< -o $@

%.o : %.c
	gcc ${FLAGS} -c $<

.PHONY: clean all
clean:
	rm -f src/client/simple_client *.o