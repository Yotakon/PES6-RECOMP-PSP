# Pruebas de escritorio del comentarista: make -C tools/comm_tests
CC ?= gcc
CFLAGS = -O1 -g -Wall -Wextra -Werror
SRC = ../../runtime/common/comm
TESTS = test_adx test_ps2tree test_voice

all: $(TESTS)
	@for t in $(TESTS); do ./$$t || exit 1; done

test_adx: test_adx.c $(SRC)/adx.c $(SRC)/bank.c
	$(CC) $(CFLAGS) -o $@ $^ -lm

test_ps2tree: test_ps2tree.c $(SRC)/ps2tree.c
	$(CC) $(CFLAGS) -o $@ $^

test_voice: test_voice.c $(SRC)/voice.c $(SRC)/adx.c $(SRC)/bank.c
	$(CC) $(CFLAGS) -o $@ $^ -lm -lpthread

clean:
	rm -f $(TESTS)
