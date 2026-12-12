CC ?= cc
CFLAGS ?= -O2 -Wall -Wextra
LIBS = -lX11 -lXft -lfontconfig

all: craftpanel

craftpanel: craftpanel.c
	$(CC) $(CFLAGS) -o craftpanel craftpanel.c $(LIBS)

clean:
	rm -f craftpanel

install: craftpanel
	install -m 0755 craftpanel /usr/local/bin/craftpanel
