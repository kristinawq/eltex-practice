CC      = gcc
CFLAGS  = -std=gnu11 -D_GNU_SOURCE -Wall -Wextra -pedantic

SERVER   = chat_server
CLIENT   = chat_client
LIB_SRC  = tcp_chat.c
LIB_HDR  = tcp_chat.h
UNITY    = unity/unity.c
TEST_SRC = $(wildcard tests/*.c)
TEST_BIN = tests/run_tests

.PHONY: all test clean

all: $(SERVER) $(CLIENT)

$(SERVER): server.c $(LIB_SRC) $(LIB_HDR)
	$(CC) $(CFLAGS) server.c $(LIB_SRC) -o $@

$(CLIENT): client.c $(LIB_SRC) $(LIB_HDR)
	$(CC) $(CFLAGS) client.c $(LIB_SRC) -o $@

$(TEST_BIN): $(TEST_SRC) $(LIB_SRC) $(LIB_HDR) $(UNITY)
	$(CC) $(CFLAGS) -Iunity -I. $(TEST_SRC) $(LIB_SRC) $(UNITY) -o $@

test: $(SERVER) $(TEST_BIN)
	./$(TEST_BIN)

clean:
	rm -rf $(SERVER) $(CLIENT) $(TEST_BIN) received
