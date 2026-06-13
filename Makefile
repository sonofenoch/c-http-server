CFLAGS = `pkg-config --cflags glib-2.0`
LDLIBS = `pkg-config --libs glib-2.0`

server: server.c
	gcc -Wall $(CFLAGS) -g -o server server.c $(LDLIBS)

clean: 
	rm server
