CC      = gcc
CFLAGS  = -std=gnu11 -D_GNU_SOURCE -Wall -Wextra -pedantic -Iunity -I.

LIB_SRC  = taxi_proto.c driver.c
TEST_BIN = tests/run_tests

.PHONY: all test clean

all: taxi

taxi: cli.c $(LIB_SRC) taxi_proto.h
	$(CC) $(CFLAGS) cli.c $(LIB_SRC) -o $@

test: $(TEST_BIN)
	./$(TEST_BIN)

$(TEST_BIN): tests/test_taxi.c $(LIB_SRC) taxi_proto.h unity/unity.c
	$(CC) $(CFLAGS) tests/test_taxi.c $(LIB_SRC) unity/unity.c -o $@

clean:
	rm -f taxi $(TEST_BIN)
