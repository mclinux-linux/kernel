CC ?= cc
CFLAGS ?= -O2 -Wall -Wextra
CFLAGS += $(shell pkg-config --cflags x11 2>/dev/null)
LIBS = -lX11 -lutil

all: craftdesktop craftterm

craftdesktop: craftdesktop.c
	$(CC) $(CFLAGS) -o craftdesktop craftdesktop.c $(LIBS)

craftterm: craftterm.c
	$(CC) $(CFLAGS) -o craftterm craftterm.c $(LIBS)

clean:
	rm -f craftdesktop craftterm

install: craftdesktop craftterm
	install -m 0755 craftdesktop /usr/local/bin/craftdesktop
	install -m 0755 craftterm /usr/local/bin/craftterm
