CC = gcc
CROSS_CC = aarch64-linux-gnu-gcc

CFLAGS = -Wall -Wextra -O2 -std=c99
THREAD_FLAGS = -lpthread

all: uart_driver_sim

uart_driver_sim: uart_driver_sim.c
	$(CC) $(CFLAGS) $< -o $@ $(THREAD_FLAGS)

cross: uart_driver_sim.c
	$(CROSS_CC) $(CFLAGS) $< -o uart_driver_sim_arm64 $(THREAD_FLAGS)

debug:
	$(CC) -Wall -Wextra -O0 -g -fsanitize=thread -std=c99 \
		uart_driver_sim.c -o uart_driver_sim_debug $(THREAD_FLAGS)

clean:
	rm -f uart_driver_sim uart_driver_sim_arm64 \
		uart_driver_sim_debug uart_driver_sim.o uds

.PHONY: all cross debug clean
