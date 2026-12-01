#include <stdint.h>
#include <stdio.h>

typedef enum {
    INIT,
    READ,
    WRITE,
    CLOSE,
    STATE_COUNT
} driver_state_t;

typedef struct{
    void (*operation)(void);
}driver_ops_t;

void init_driver(void) {
    printf("Driver initialized.\n");
}

void read_driver(void) {
    printf("Reading from driver.\n");
}

void write_driver(void) {
    printf("Writing to driver.\n");
}

void close_driver(void) {
    printf("Driver closed.\n");
}

static const driver_ops_t driver_ops[STATE_COUNT] = {
    [INIT] = {init_driver },
    [READ] = {read_driver },
    [WRITE] = {write_driver },
    [CLOSE] = {close_driver }
};

static void driver_execute_state(driver_state_t state) {
    if (state >= STATE_COUNT) {
        printf("Invalid state.\n");
        return;
    }

    if(driver_ops[state].operation != NULL) {
        driver_ops[state].operation();
    } else {
        printf("No operation defined for this state.\n");
    }

}

int main() {
    driver_state_t current_state = INIT;
    driver_execute_state(current_state);
    current_state = READ;
    driver_execute_state(current_state);
    current_state = WRITE;
    driver_execute_state(current_state);
    current_state = CLOSE;
    driver_execute_state(current_state);
    return 0;
}