CFLAGS ?= -O2
override CFLAGS += -Wall -Wextra -std=gnu11 -D_GNU_SOURCE $(EXTRA_CFLAGS)
override LDFLAGS += $(EXTRA_LDFLAGS)
DESTDIR ?=
CORE := proto.c session.c jbuf.c
HDRS := $(wildcard *.h)
TESTS := test/test_proto test/test_session test/test_jbuf
TOOLS := test/rtpsend test/rtpcmp

all: discrtp

discrtp: main.c out.c mdns.c $(CORE) $(HDRS)
	$(CC) $(CFLAGS) -o $@ main.c out.c mdns.c $(CORE) $(LDFLAGS) -ldisc -lasound -lavahi-client -lavahi-common -lpthread

test/test_%: test/test_%.c $(CORE) $(HDRS)
	$(CC) $(CFLAGS) -I. -o $@ $< $(CORE) $(LDFLAGS) -lm

test/rtpsend: test/rtpsend.c proto.c proto.h
	$(CC) $(CFLAGS) -I. -o $@ test/rtpsend.c proto.c $(LDFLAGS) -lm

test/rtpcmp: test/rtpcmp.c
	$(CC) $(CFLAGS) -o $@ $< $(LDFLAGS)

test: $(TESTS) $(TOOLS)
	@for t in $(TESTS); do ./$$t || exit 1; done

install: all
	install -D -m 0755 discrtp $(DESTDIR)/usr/bin/discrtp

clean:
	rm -f discrtp $(TESTS) $(TOOLS)

.PHONY: all test install clean
