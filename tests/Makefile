CFLAGS = -O2 -Wall -Wextra -pthread
KDIR  ?= /lib/modules/$(shell uname -r)/build

sbtest: main.c util.c tests.c stress.c sbtest.h
	$(CC) $(CFLAGS) -o sbtest main.c util.c tests.c stress.c

broken:
	for v in nolock sleeplocked; do \
		mkdir -p broken/$$v && cp ../sbpipe.c ../Makefile broken/$$v/ && \
		$(MAKE) -C broken/$$v KDIR=$(KDIR) BROKEN=$$v || exit 1; \
	done

clean:
	rm -f sbtest
	rm -rf broken

.PHONY: broken clean
