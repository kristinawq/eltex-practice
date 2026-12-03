CC      = gcc
CFLAGS  = -std=gnu11 -D_GNU_SOURCE -Wall -Wextra -pedantic

LIB_SRC  = rawudp.c client_table.c echo_proto.c
LIB_HDR  = rawudp.h client_table.h echo_proto.h
UNITY    = unity/unity.c
TEST_SRC = $(wildcard tests/*.c)
TEST_BIN = tests/run_tests

.PHONY: all test clean

all: echo_server echo_client

echo_server: echo_server.c $(LIB_SRC) $(LIB_HDR)
	$(CC) $(CFLAGS) echo_server.c $(LIB_SRC) -o $@

echo_client: echo_client.c $(LIB_SRC) $(LIB_HDR)
	$(CC) $(CFLAGS) echo_client.c $(LIB_SRC) -o $@

$(TEST_BIN): $(TEST_SRC) $(LIB_SRC) $(LIB_HDR) $(UNITY)
	$(CC) $(CFLAGS) -Iunity -I. $(TEST_SRC) $(LIB_SRC) $(UNITY) -o $@

test: echo_server $(TEST_BIN)
	./$(TEST_BIN)

clean:
	rm -f echo_server echo_client $(TEST_BIN)
