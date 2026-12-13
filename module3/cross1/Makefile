CC       = gcc
CFLAGS   = -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -pedantic -g
UNITY    = unity
TESTS    = tests

COMMON   = rawudp.o signals.o netutil.o
SRV_OBJS = server.o clients.o $(COMMON)
CLI_OBJS = client.o $(COMMON)
LIB_OBJS = server.o client.o clients.o $(COMMON)
TEST_BIN = $(TESTS)/test_runner

all: server client

server: server_main.o $(SRV_OBJS)
	$(CC) $(CFLAGS) -o $@ $^

client: client_main.o $(CLI_OBJS)
	$(CC) $(CFLAGS) -o $@ $^

%.o: %.c *.h
	$(CC) $(CFLAGS) -c $< -o $@

$(TESTS)/test_echo.o: $(TESTS)/test_echo.c *.h
	$(CC) $(CFLAGS) -I. -I$(UNITY) -c $< -o $@

$(UNITY)/unity.o: $(UNITY)/unity.c
	$(CC) -std=c11 -g -I$(UNITY) -c $< -o $@

$(TEST_BIN): $(TESTS)/test_echo.o $(UNITY)/unity.o $(LIB_OBJS)
	$(CC) $(CFLAGS) -o $@ $^

test: $(TEST_BIN)
	./$(TEST_BIN)

clean:
	rm -f *.o $(TESTS)/*.o $(UNITY)/*.o server client $(TEST_BIN)

.PHONY: all test clean
