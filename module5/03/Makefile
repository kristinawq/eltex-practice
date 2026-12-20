obj-m += kbleds_sysfs.o

KDIR := /lib/modules/$(shell uname -r)/build
PWD := $(shell pwd)

all: module check_leds

module:
	$(MAKE) -C $(KDIR) M=$(PWD) modules

check_leds: check_leds.c
	$(CC) -Wall -Wextra -O2 -o $@ $<

clean:
	$(MAKE) -C $(KDIR) M=$(PWD) clean
	rm -f check_leds

.PHONY: all module clean
