obj-m += netlink_demo.o

KDIR := /lib/modules/$(shell uname -r)/build
PWD := $(shell pwd)

all: module netlink_client

module:
	$(MAKE) -C $(KDIR) M=$(PWD) modules

netlink_client: netlink_client.c netlink_proto.h
	$(CC) -Wall -Wextra -O2 -o $@ $<

clean:
	$(MAKE) -C $(KDIR) M=$(PWD) clean
	rm -f netlink_client

.PHONY: all module clean
