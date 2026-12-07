# define _POSIX_C_SOURCE 200809L

# include <stdio.h>
# include <stdint.h>
# include <string.h>
# include <errno.h>
# include <stdlib.h>
# include <inttypes.h>
# include <sys/mman.h>
# include <unistd.h>
# include <pthread.h>
# include <stddef.h>
# include <time.h>
# include <stdarg.h>

# define BIT(n) (1U << (n))
# define UCR1_UARTEN (BIT(0))
# define UCR1_TXEN (BIT(3))
# define UCR1_RXEN (BIT(2))
# define USR_TXREADY (BIT(7))
# define SIMULATED_CHIP_ID 0x1234ABCDU
# define QUEUE_SIZE 16
# define LOG_MAX_SIZE (1024U * 1024U)
# define LOG_PATH_SIZE 1024U
# define LOG_MESSAGE_SIZE 1024U

static FILE *log_file = NULL;
static pthread_mutex_t log_mutex = PTHREAD_MUTEX_INITIALIZER;
static char active_log_path[LOG_PATH_SIZE];
static uint32_t log_rotation_index = 1U;
static volatile uint8_t running = 1U;
static pthread_mutex_t state_mutex = PTHREAD_MUTEX_INITIALIZER;
static uint32_t baud_rate = 115200U;
static uint8_t verbose_logging_enabled = 0U;
static char *log_file_path = "uart_driver.log";
static void *chip_id_mapping = NULL;
const static volatile uint32_t *chip_id = NULL;

typedef struct {
    volatile uint32_t CR1;
    volatile uint32_t SR;
    volatile uint32_t DR;
    volatile uint32_t BRR;
}UART_Regs;

static UART_Regs uart_hw;

typedef enum{
    EVT_TX_DONE,
    EVT_RX_DATA,
    EVT_ERROR,
    EVT_RESET,
    EVT_SHUTDOWN
} event_t;

typedef struct {
    event_t event;
    uint32_t data;
} Event;

static Event event_queue[QUEUE_SIZE];
static uint32_t front = 0U;
static uint32_t rear = 0U;
static uint32_t count = 0U;
static uint32_t dropped_events_count = 0U;
static pthread_mutex_t queue_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t queue_not_empty = PTHREAD_COND_INITIALIZER;

typedef struct {
    int32_t (*const init)(uint32_t baud);
    int32_t(*const send)(const uint8_t * data, size_t length);
    int32_t(*const recv)(uint8_t * buffer, size_t length);
    void(*const deinit)(void);
} uart_ops;

typedef enum{
    UART_UNINT,
    UART_IDLE,
    UART_TX,
    UART_RX,
    UART_ERROR
} UartState;
static UartState uart_state = UART_UNINT;

static const uart_ops uart_driver = {
    .init = uart_init,
    .send = uart_send,
    .recv = uart_recv,
    .deinit = uart_deinit
};

static void logger_write(const char *level, const char *format, ...)
{
    time_t current_time;
    struct tm time_info;
    char timestamp[16];
    char message[LOG_MESSAGE_SIZE];
    char output[LOG_MESSAGE_SIZE + 64U];

    va_list args;

    current_time = time(NULL);

    if (localtime_r(&current_time, &time_info) == NULL) 
    {
        (void)snprintf(timestamp, sizeof(timestamp), "[00:00:00]");
    } 
    else 
    {
        (void)strftime(timestamp, sizeof(timestamp),"[%H:%M:%S]", &time_info);
    }
    va_start(args, format);
    (void)vsnprintf(message, sizeof(message), format, args);
    va_end(args);
    (void)snprintf(output, sizeof(output),"%s %s | %s\n",timestamp, level, message);
    pthread_mutex_lock(&log_mutex);
    if (log_file != NULL) {
        if (fseek(log_file, 0L, SEEK_END) == 0) {
            long current_size = ftell(log_file);
            size_t entry_size = strlen(output);
            if (current_size >= 0 &&((uint64_t)current_size + entry_size) > LOG_MAX_SIZE) 
            {
                if (logger_rotate() != 0) {
                    log_file = NULL;
                }
            }
        }

        if (log_file != NULL) {
            if (fputs(output, log_file) == EOF ||
                fflush(log_file) != 0) {
                (void)fclose(log_file);
                log_file = NULL;
            }
        }
    }

    if (verbose_logging_enabled != 0U || log_file == NULL) {
        (void)fputs(output, stdout);
    }
    pthread_mutex_unlock(&log_mutex);
}

static int logger_rotate(void)
{
    char rotated_path[LOG_PATH_SIZE];
    const char *slash = strrchr(active_log_path, '/');
    const char *dot = strrchr(active_log_path, '.');
    if (dot != NULL && slash != NULL && dot < slash) {
        dot = NULL;
    }

    if (dot != NULL) {
        int base_length = (int)(dot - active_log_path);
        (void)snprintf(rotated_path, sizeof(rotated_path),"%.*s_%" PRIu32 "%s",base_length,active_log_path,log_rotation_index,dot);
    } else {
        (void)snprintf(rotated_path, sizeof(rotated_path),"%s_%" PRIu32, active_log_path,log_rotation_index);
    }

    if (log_file != NULL) {
        (void)fclose(log_file);
        log_file = NULL;
    }
    log_file = fopen(rotated_path, "a+");
    if (log_file == NULL) {
        return -1;
    }
    (void)snprintf(active_log_path, sizeof(active_log_path),"%s", rotated_path);
    log_rotation_index++;
    return 0;
}

static int logger_init(void)
{
    (void)snprintf(active_log_path, sizeof(active_log_path),"%s", log_file_path);
    pthread_mutex_lock(&log_mutex);
    log_file = fopen(active_log_path, "a+");
    pthread_mutex_unlock(&log_mutex);
    if (log_file == NULL) {
        logger_write("ERROR", "E-13: Unable to open log file '%s': %s. " "Falling back to stdout.", log_file_path, strerror(errno));
        return -1;
    }
    return 0;
}

static void logger_close(void)
{
    pthread_mutex_lock(&log_mutex);
    if (log_file != NULL) {
        (void)fclose(log_file);
        log_file = NULL;
    }
    pthread_mutex_unlock(&log_mutex);
}

static UartState uart_get_state(void)
{
    UartState current_state;
    pthread_mutex_lock(&state_mutex);
    current_state = uart_state;
    pthread_mutex_unlock(&state_mutex);
    return current_state;
}

static const char *uart_state_name(UartState state)
{
    switch (state) {
        case UART_UNINIT: return "UART_UNINIT";
        case UART_IDLE:   return "UART_IDLE";
        case UART_TX:     return "UART_TX";
        case UART_RX:     return "UART_RX";
        case UART_ERROR:  return "UART_ERROR";
        default:          return "UNKNOWN";
    }
}


static void *watchdog_thread(void *arg)
{
    (void)arg;
    uint32_t error_count = 0U;
    while (system_is_running() != 0U) {
        struct timespec delay = {
            .tv_sec = 2,
            .tv_nsec = 0
        };

        (void)nanosleep(&delay, NULL);
    if (system_is_running() == 0U) {
        break;
    }
    pthread_mutex_lock(&state_mutex);
    if (uart_state == UART_ERROR) {
        error_count++;
    } 
    else {
        error_count = 0U;
    }
        pthread_mutex_unlock(&state_mutex);
        if (error_count > 1U) {
            printf("[WATCHDOG] UART error persists. Attempting recovery\n");
            uart_reset();
            error_count = 0U;
        }
        pthread_mutex_lock(&queue_mutex);
        if (dropped_events_count > 0U) { printf("[WATCHDOG] Warning: %" PRIu32 " events dropped\n",dropped_events_count);
            dropped_events_count = 0U;
        }
        pthread_mutex_unlock(&queue_mutex);
    }
    return NULL;
}


static void *event_consumer(void *arg)
{
    (void)arg;
    Event current_event;
    while (1) {

        pthread_mutex_lock(&queue_mutex);
        while (count == 0U && running != 0U) {
            pthread_cond_wait(&queue_not_empty, &queue_mutex);
        }
        if (count == 0U && running == 0U) {
            pthread_mutex_unlock(&queue_mutex);
            break;
        }
        current_event = event_queue[rear];
        rear = (rear + 1U) % QUEUE_SIZE;
        count--;

        pthread_mutex_unlock(&queue_mutex);
        switch (current_event.event) {

        case EVT_TX_DONE:
            printf("[EVENT] Transmission completed: %" PRIu32 " bytes sent\n",
                   current_event.data);
            break;

        case EVT_RX_DATA:
            printf("[EVENT] Reception completed: %" PRIu32 " bytes received\n",
                   current_event.data);
            break;

        case EVT_ERROR:
            printf("[EVENT] UART error detected\n");
            uart_reset();
            printf("[EVENT] UART recovery requested\n");
            break;

        case EVT_RESET:
            printf("[EVENT] UART driver reset\n");
            break;

        case EVT_SHUTDOWN:
            printf("[EVENT] UART shutdown\n");
            return NULL;

        default:
            printf("[EVENT] Unknown event received\n");
            break;
        }
    }

    return NULL;
}

static void *isr_simulator(void *arg)
{
    (void)arg;

    while (system_is_running() != 0U) {

        struct timespec delay = {
            .tv_sec = 0,
            .tv_nsec = 500000000L
        };

        (void)nanosleep(&delay, NULL);

        if (running == 0U) {
            break;
        }

        uint32_t rx_bytes = (uint32_t)(rand() % 8) + 1U;

        (void)queue_push(EVT_RX_DATA, rx_bytes);
    }

    return NULL;
}

static void uart_transition(UartState new_state, const char *reason)
{
    UartState previous_state;

    pthread_mutex_lock(&state_mutex);

    previous_state = uart_state;
    uart_state = new_state;

    pthread_mutex_unlock(&state_mutex);

    printf("[UART] %s -> %s | %s\n",
           uart_state_name(previous_state),
           uart_state_name(new_state),
           reason);
}

static int32_t uart_state_error(const char *reason)
{
    logger_write("ERROR", "E-10: %s", reason);

    uart_transition(UART_ERROR, reason);

    (void)queue_push(EVT_ERROR, 0U);

    return -1;
}

static void uart_deinit(void)
{
    pthread_mutex_lock(&state_mutex);

    uart_hw.CR1 = 0U;
    uart_state = UART_UNINIT;

    pthread_mutex_unlock(&state_mutex);

    logger_write("INFO",
                 "[UART] Driver deinitialized. "
                 "State changed to UART_UNINIT");

    (void)queue_push(EVT_SHUTDOWN, 0U);
}


static int32_t uart_recv(uint8_t *buffer, size_t length)
{
    if (uart_get_state() != UART_IDLE) {
        return uart_state_error(
            "E-10: UART not in IDLE state for reception");
    }

    if (buffer == NULL || length == 0U) {
        logger_write("ERROR",
                     "Invalid reception buffer or length");
        return -1;
    }

    pthread_mutex_lock(&state_mutex);
    uart_state = UART_RX;
    pthread_mutex_unlock(&state_mutex);

    logger_write("INFO",
                 "[UART] UART_IDLE -> UART_RX | Starting reception");

    uint32_t bytes_received = 0U;

    for (size_t i = 0U; i < length; i++) {
        buffer[i] = (uint8_t)uart_hw.DR;
        bytes_received++;
    }

    pthread_mutex_lock(&state_mutex);
    uart_state = UART_IDLE;
    pthread_mutex_unlock(&state_mutex);

    logger_write("INFO",
                 "[UART] UART_RX -> UART_IDLE | Reception completed");

    (void)queue_push(EVT_RX_DATA, bytes_received);

    return (int32_t)bytes_received;
}


static int32_t uart_send(const uint8_t *data, size_t length)
{
    if (uart_get_state() != UART_IDLE) {
        return uart_state_error(
            "E-10: UART not in IDLE state for transmission");
    }

    if (data == NULL || length == 0U) {
        logger_write("ERROR",
                     "Invalid transmission buffer or length");
        return -1;
    }

    pthread_mutex_lock(&state_mutex);
    uart_state = UART_TX;
    pthread_mutex_unlock(&state_mutex);

    logger_write("INFO",
                 "[UART] UART_IDLE -> UART_TX | Starting transmission");

    uint32_t bytes_sent = 0U;

    for (size_t i = 0U; i < length; i++) {

        if ((uart_hw.SR & USR_TXREADY) == 0U) {
            break;
        }

        uart_hw.DR = (uint32_t)data[i];
        bytes_sent++;
    }

    pthread_mutex_lock(&state_mutex);
    uart_state = UART_IDLE;
    pthread_mutex_unlock(&state_mutex);

    logger_write("INFO",
                 "[UART] UART_TX -> UART_IDLE | Transmission completed");

    (void)queue_push(EVT_TX_DONE, bytes_sent);

    return (int32_t)bytes_sent;
}


static int32_t uart_init(uint32_t baud)
{
    if (uart_get_state() != UART_UNINIT) {
        return uart_state_error("E-10: UART already initialized");
    }

    pthread_mutex_lock(&state_mutex);

    uart_hw.BRR = baud;
    uart_hw.CR1 |= UCR1_UARTEN;
    uart_hw.CR1 |= UCR1_TXEN;
    uart_hw.CR1 |= UCR1_RXEN;

    uart_state = UART_IDLE;

    pthread_mutex_unlock(&state_mutex);

    logger_write("INFO",
                 "[UART] UART_UNINIT -> UART_IDLE | UART initialized");

    (void)queue_push(EVT_TX_DONE, 0U);

    return 0;
}

static void uart_reset(void)
{
    pthread_mutex_lock(&state_mutex);

    if (uart_state != UART_ERROR) {
        pthread_mutex_unlock(&state_mutex);

        logger_write("WARN",
                     "UART reset requested outside ERROR state");
        return;
    }

    uart_hw.SR = 0U;
    uart_state = UART_IDLE;

    pthread_mutex_unlock(&state_mutex);

    logger_write("INFO",
                 "[UART] UART_ERROR -> UART_IDLE | UART reset");

    (void)queue_push(EVT_RESET, 0U);
}

static int queue_push(event_t event, uint32_t data) {
    pthread_mutex_lock(&queue_mutex);
    if (count == QUEUE_SIZE) {
        fprintf(stderr, "Event queue is full. Dropping event: %d\n", event);
        dropped_events_count++;
        pthread_mutex_unlock(&queue_mutex);
        return -1;
    }
    event_queue[front].event = event;
    event_queue[front].data = data;
    front = (front + 1U) % QUEUE_SIZE;
    count++;
    pthread_cond_signal(&queue_not_empty);
    pthread_mutex_unlock(&queue_mutex);
    return 0;
}

static int queue_wait_pop(Event *event_out){
    if (event_out == NULL) {
        return -1;
    }

    pthread_mutex_lock(&queue_mutex);

    while (count == 0U) {
        pthread_cond_wait(&queue_not_empty, &queue_mutex);
    }

    event_out->event = event_queue[rear].event;
    event_out->data = event_queue[rear].data;

    rear = (rear + 1U) % QUEUE_SIZE;
    count--;

    pthread_mutex_unlock(&queue_mutex);

    return 0;
}

static int queue_pop(Event *eventOut) {
    if (eventOut == NULL ) {
        return -1;
    }

    pthread_mutex_lock(&queue_mutex);
    if (count == 0) {
        pthread_mutex_unlock(&queue_mutex);
        return -1;
    }
    eventOut->event = event_queue[rear].event;
    eventOut->data = event_queue[rear].data;
    rear = (rear + 1U) % QUEUE_SIZE;
    count--;
    pthread_mutex_unlock(&queue_mutex);
    return 0;
}

static uint32_t queue_size(void) {
    pthread_mutex_lock(&queue_mutex);
    uint32_t current_count = count;
    pthread_mutex_unlock(&queue_mutex);
    return current_count;
}

static uint8_t system_is_running(void)
{
    uint8_t status;

    pthread_mutex_lock(&queue_mutex);
    status = running;
    pthread_mutex_unlock(&queue_mutex);

    return status;
}

static void stop_system(void)
{
    pthread_mutex_lock(&queue_mutex);
    running = 0U;
    pthread_cond_broadcast(&queue_not_empty);
    pthread_mutex_unlock(&queue_mutex);
}


static int chip_id_init(void)
{
    char temp_path[] = "/tmp/chip_id_XXXXXX";
    int fd;
    size_t allocate_size = 64U;
    uint32_t simulated_id = SIMULATED_CHIP_ID;
    ssize_t bytes_written;
    fd = mkstemp(temp_path);
    if (fd == -1) {logger_write("ERROR", "E-12: Temporary file creation failed: %s", strerror(errno));
        return -1;
    }

    if (ftruncate(fd, (off_t)allocate_size) == -1) { logger_write("ERROR", "E-12: Temporary file sizing failed: %s", strerror(errno));
        close(fd);
        unlink(temp_path);
        return -1;
    }
    bytes_written = write(fd, &simulated_id, sizeof(simulated_id));
    if (bytes_written != (ssize_t)sizeof(simulated_id)) {
        logger_write("ERROR", "E-12: Chip ID write failed: %s", strerror(errno));
        close(fd);
        unlink(temp_path);
        return -1;
    }

    chip_id_mapping = mmap(NULL, allocate_size,PROT_READ, MAP_SHARED, fd, 0);
    if (chip_id_mapping == MAP_FAILED) {
        chip_id_mapping = NULL;
        logger_write("ERROR", "E-12: Chip ID mapping failed: %s", strerror(errno));
        close(fd);
        unlink(temp_path);
        return -1;
    }
    chip_id = (const volatile uint32_t *)chip_id_mapping;
    close(fd);
    unlink(temp_path);
    logger_write("INFO", "Simulated chip ID: 0x%08" PRIX32, *chip_id);
    return 0;
}

static void chip_id_cleanup(void){
    if (chip_id_mapping != NULL) { munmap(chip_id_mapping, 64U);
        chip_id_mapping = NULL;
        chip_id = NULL;
    }
}

static void stop_system(void)
{
    pthread_mutex_lock(&queue_mutex);
    running = 0U;
    pthread_cond_broadcast(&queue_not_empty);
    pthread_mutex_unlock(&queue_mutex);
}

int main(int argc, char *argv[])
{
    char *endptr = NULL;
    pthread_t isr_thread;
    pthread_t consumer_thread;
    pthread_t watchdog;
    uint8_t consumer_started = 0U;
    uint8_t isr_started = 0U;
    uint8_t watchdog_started = 0U;
    int rc;
    for (int i = 1; i < argc; i++) {

        if (strcmp(argv[i], "--baud") == 0) {

            if (i + 1 >= argc) {
                fprintf(stderr, "ERROR: Missing value for --baud\n");
                return 1;
            }

            errno = 0;
            unsigned long value = strtoul(argv[i + 1], &endptr, 10);
            if (endptr == argv[i + 1] || *endptr != '\0' || errno == ERANGE || value < 9600U || value > UINT32_MAX) {
                fprintf(stderr, "ERROR: Invalid baud rate\n");
                return 1;
            }
            baud_rate = (uint32_t)value;
            i++;
        } else if (strcmp(argv[i], "--verbose") == 0) {
            verbose_logging_enabled = 1U;
        } else if (strcmp(argv[i], "--log") == 0) {
            if (i + 1 >= argc || argv[i + 1][0] == '\0') {
                fprintf(stderr, "ERROR: Missing log file path\n");
                return 1;
            }
            log_file_path = argv[++i];
        } else {
            fprintf(stderr,
                    "Usage: ./uart_driver_sim "
                    "[--baud value] [--log path] [--verbose]\n");

            return 1;
        }
    }
    (void)logger_init();
    logger_write("INFO", "UART simulator starting");
    logger_write("INFO", "Configured baud rate: %" PRIu32,baud_rate);
    if (chip_id_init() != 0) {
        logger_write("WARN", "Continuing without chip ID feature");
    }
    rc = pthread_create(&consumer_thread, NULL,event_consumer, NULL);
    if (rc != 0) {
        logger_write("ERROR", "E-14: Event consumer creation failed: %s", strerror(rc));
        goto thread_error;
    }
    consumer_started = 1U;
    rc = pthread_create(&isr_thread, NULL,isr_simulator, NULL);
    if (rc != 0) {
        logger_write("ERROR","E-14: ISR creation failed: %s",strerror(rc));
        goto thread_error;
    }
    isr_started = 1U;
    rc = pthread_create(&watchdog, NULL, watchdog_thread, NULL);
    if (rc != 0) {
        logger_write("ERROR", "E-14: Watchdog creation failed: %s",strerror(rc));
        goto thread_error;
    }
    watchdog_started = 1U;
    if (uart_driver.init(baud_rate) == 0) 
    {
        const uint8_t tx_data[] = { 'H', 'i' };
        uint8_t rx_data[2] = { 0U, 0U };
        uart_hw.SR |= USR_TXREADY;
        (void)uart_driver.send(tx_data, sizeof(tx_data));
        uart_hw.DR = 0x41U;
        (void)uart_driver.recv(rx_data, sizeof(rx_data));
    }
    uart_driver.deinit();
    stop_system();
    if (consumer_started != 0U) {
        (void)pthread_join(consumer_thread, NULL);
    }
    if (isr_started != 0U) {
        (void)pthread_join(isr_thread, NULL);
    }
    if (watchdog_started != 0U) {
        (void)pthread_join(watchdog, NULL);
    }
    chip_id_cleanup();
    logger_write("INFO", "UART simulator stopped");
    logger_close();
    return 0;

thread_error:

    stop_system();
    if (consumer_started != 0U) {
        (void)pthread_join(consumer_thread, NULL);
    }
    if (isr_started != 0U) {
        (void)pthread_join(isr_thread, NULL);
    }
    if (watchdog_started != 0U) {
        (void)pthread_join(watchdog, NULL);
    }
    chip_id_cleanup();
    logger_close();
    return 1;
}