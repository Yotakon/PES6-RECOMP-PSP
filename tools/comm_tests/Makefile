# Pruebas de escritorio del comentarista: make -C tools/comm_tests
CC ?= gcc
CFLAGS = -O1 -g -Wall -Wextra -Werror
SRC = ../../runtime/common/comm
GAME = test_director test_roots_r1 test_roots_r2 test_roots_r3 test_roots_r3_director test_roots_r4 test_roots_r5
TESTS = test_adx test_ps2tree test_voice test_matchlog $(GAME)
GAME_SRC = game_support.c $(addprefix $(SRC)/,bank.c adx.c ps2tree.c director.c roots_r1.c roots_r2.c roots_r3.c roots_r4.c roots_r5.c)

all: $(TESTS)
	@for t in $(TESTS); do ./$$t || exit 1; done

test_matchlog: test_matchlog.c $(GAME_SRC) $(SRC)/matchlog.c game_support.h $(SRC)/matchlog.h
	$(CC) $(CFLAGS) -Wno-unused-parameter -DPES6_HOST -o $@ test_matchlog.c $(GAME_SRC) $(SRC)/matchlog.c -lm

test_adx: test_adx.c $(SRC)/adx.c $(SRC)/bank.c
	$(CC) $(CFLAGS) -o $@ $^ -lm

test_ps2tree: test_ps2tree.c $(SRC)/ps2tree.c
	$(CC) $(CFLAGS) -o $@ $^

test_voice: test_voice.c $(SRC)/voice.c $(SRC)/adx.c $(SRC)/bank.c
	$(CC) $(CFLAGS) -o $@ $^ -lm -lpthread

$(GAME): %: %.c $(GAME_SRC) game_support.h $(wildcard $(SRC)/*.h)
	$(CC) $(CFLAGS) -Wno-unused-parameter -DPES6_HOST -o $@ $< $(GAME_SRC) -lm

clean:
	rm -f $(TESTS)
