CC       = gcc
CFLAGS   = -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -pedantic -g
UNITY    = unity
TESTS    = tests

LIB_OBJS = ipc.o driver.o registry.o taxi.o commands.o signals.o
TEST_BIN = $(TESTS)/test_runner

all: taxi

taxi: main.o $(LIB_OBJS)
	$(CC) $(CFLAGS) -o $@ $^

%.o: %.c *.h
	$(CC) $(CFLAGS) -c $< -o $@

$(TESTS)/test_taxi.o: $(TESTS)/test_taxi.c *.h
	$(CC) $(CFLAGS) -I. -I$(UNITY) -c $< -o $@

$(UNITY)/unity.o: $(UNITY)/unity.c
	$(CC) -std=c11 -g -I$(UNITY) -c $< -o $@

$(TEST_BIN): $(TESTS)/test_taxi.o $(UNITY)/unity.o $(LIB_OBJS)
	$(CC) $(CFLAGS) -o $@ $^

test: $(TEST_BIN)
	./$(TEST_BIN)

clean:
	rm -f *.o $(TESTS)/*.o $(UNITY)/*.o taxi $(TEST_BIN)

.PHONY: all test clean
