/*
 * main.c - Entry point for the communications module.
 *
 * Opens the USB ports to the sensor module and the steering module,
 * starts one read thread per port and the calculation thread, then waits
 * until the program is stopped with Ctrl+C or a port fails.
 *
 * Usage: ./communications_module [sensor device] [steering device]
 *        defaults: /dev/ttyUSB0 /dev/ttyUSB1
 */
#include <stdio.h>
#include <string.h>
#include <signal.h>
#include <pthread.h>
#include <unistd.h>
#include "port.h"
#include "uart_definitions.h"
#include "command.h"
#include "calculation_thread.h"

#define USB0   "/dev/ttyUSB0"
#define USB1 "/dev/ttyUSB1"


/* Set to 0 to make every loop in the program stop. */
static volatile sig_atomic_t running = 1;
static calc_args_t ctx = { .running = &running };

static void on_signal(int sig)
{
    (void)sig;
    running = 0;
}

/* Reads from one port until the program stops or the port fails. */
static void *port_thread(void *arg)
{
    int fd = *(int *)arg;

    if (poll_port(fd, &running) != 0)
        fprintf(stderr, "Port thread stopped because of an error\n");

    running = 0;    // without both ports there is nothing to do: stop everything
    return NULL;
}

static int initialize_ports(int* sensor_fd, int* steering_fd){

    *steering_fd = -1;
    *sensor_fd = -1;
    int fd0 = open_port(USB0, BAUD_RATE);

    if (fd0 < 0){
        printf("invalid fd0\n");
        return 1;
    }

    int fd1 = open_port(USB1, BAUD_RATE);

    if (fd1 < 0) {
        printf("invalid fd1\n");
        close(fd0);
        return 1;
    }

    switch (identify_port(fd0, 1000)){
    case FD_SENSOR_MODULE:
        *sensor_fd = fd0;
        break;
    case FD_STEERING_MODULE:
        *steering_fd = fd0;
        break;
    default:
        printf("Port0 unable to identify\n");
        close(fd0);
        close(fd1);
        return 1;
    }

    switch (identify_port(fd1, 1000)){
    case FD_SENSOR_MODULE:
        *sensor_fd = fd1;
        break;
    case FD_STEERING_MODULE:
        *steering_fd = fd1;
        break;
    default:
        printf("Port1 unable to identify\n");
        close(fd0);
        close(fd1);
        return 1;
    }

    if (*sensor_fd < 0 || *steering_fd < 0) {
        fprintf(stderr, "Could not find both modules (sensor fd %d, steering fd %d)\n",
        *sensor_fd, *steering_fd);
        close(fd0);
        close(fd1);
    return 1;
}

    printf("Sensor fd: %d, steering: %d. Press Ctrl+C to stop.\n",
           *sensor_fd, *steering_fd);
    return 0;

}

int main(void)
{

    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    int sensor_fd, steering_fd;
    if (initialize_ports(&sensor_fd, &steering_fd) != 0)
        return 1;


    ctx.steering_fd = steering_fd;


    pthread_t sensor_tid, steering_tid, calc_tid, command_tid;
    pthread_create(&sensor_tid, NULL, port_thread, &sensor_fd);
    pthread_create(&steering_tid, NULL, port_thread, &steering_fd);
    pthread_create(&calc_tid, NULL, calculation_thread, (void *)&ctx);
    pthread_create(&command_tid, NULL, command_thread,(void*) &running);
    

    pthread_join(sensor_tid, NULL);
    pthread_join(steering_tid, NULL);
    pthread_join(calc_tid, NULL);
    pthread_join(command_tid, NULL);

    close(sensor_fd);
    close(steering_fd);
    printf("Stopped.\n");
    return 0;
}


/*int main(int argc, char *argv[]){


    const char *sensor_device   = (argc > 1) ? argv[1] : SENSOR_DEVICE;
    const char *steering_device = (argc > 2) ? argv[2] : STEERING_DEVICE;

    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    pthread_t command_tid;
    printf("Creating thread");
    pthread_create(&command_tid, NULL, command_thread,(void*) &running);

    pthread_join(command_tid, NULL);

    printf("Stopped.\n");
    return 0;

    return 0;
}*/
