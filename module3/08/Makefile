CC      = gcc
CFLAGS  = -std=gnu11 -D_GNU_SOURCE -Wall -Wextra -pedantic

CHAT_BIN    = udp_chat
SNIFF_BIN   = udp_sniffer
CHAT_SRC    = udp_chat.c
SNIFF_SRC   = sniffer.c
UNITY       = unity/unity.c
TEST_SRC    = $(wildcard tests/*.c)
TEST_BIN    = tests/run_tests

.PHONY: all test clean

all: $(CHAT_BIN) $(SNIFF_BIN)

$(CHAT_BIN): main.c $(CHAT_SRC) udp_chat.h
	$(CC) $(CFLAGS) main.c $(CHAT_SRC) -o $@

$(SNIFF_BIN): sniffer_main.c $(SNIFF_SRC) sniffer.h $(CHAT_SRC) udp_chat.h
	$(CC) $(CFLAGS) sniffer_main.c $(SNIFF_SRC) $(CHAT_SRC) -o $@

$(TEST_BIN): $(TEST_SRC) $(SNIFF_SRC) $(CHAT_SRC) sniffer.h udp_chat.h $(UNITY)
	$(CC) $(CFLAGS) -Iunity -I. $(TEST_SRC) $(SNIFF_SRC) $(CHAT_SRC) $(UNITY) -o $@

test: $(TEST_BIN)
	./$(TEST_BIN)

clean:
	rm -f $(CHAT_BIN) $(SNIFF_BIN) $(TEST_BIN)
