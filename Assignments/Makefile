CC = gcc
CFLAGS = -Wall -Wextra -O2 -std=c99 -g -pthread

TARGET = uds
SOURCE = uart_driver_sim.c
OBJECTS = uart_driver_sim.o

all: $(TARGET)

$(TARGET): $(OBJECTS)
	$(CC) $(CFLAGS) -o $@ $(OBJECTS)

$(OBJECTS): $(SOURCE)
	$(CC) $(CFLAGS) -c $(SOURCE) -o $(OBJECTS)

.PHONY: clean install

install: $(TARGET)
	mkdir -p "$(HOME)/bin"
	cp $(TARGET) "$(HOME)/bin/"

clean:
	rm -f $(OBJECTS) $(TARGET)
