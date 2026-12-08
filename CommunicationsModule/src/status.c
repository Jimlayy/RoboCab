/*
 * status.c - Sends status messages to pi_server.py over a Unix datagram socket.
 * See status.h.
 */
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/un.h>
#include "status.h"

#define STATUS_SOCK_PATH "/tmp/robocab_status.sock"   // must match STATUS_SOCK_PATH in pi_server.py

static int fd = -1;
static struct sockaddr_un addr = { .sun_family = AF_UNIX };
static pthread_once_t once = PTHREAD_ONCE_INIT;

/* Runs once, the first time a message is sent */
static void open_socket(void)
{
    // Non-blocking: if pi_server.py is slow or gone, drop the message instead of waiting
    fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_NONBLOCK, 0);
    if (fd < 0)
        perror("status socket");
    strncpy(addr.sun_path, STATUS_SOCK_PATH, sizeof addr.sun_path - 1);
}

static void send_message(bool print, const char *fmt, va_list ap)
{
    char msg[256];
    vsnprintf(msg, sizeof msg, fmt, ap);
    if (print)
        printf("[status] %s\n", msg);

    pthread_once(&once, open_socket);
    if (fd >= 0)   // errors are ignored: the GUI may simply not be connected
        (void)sendto(fd, msg, strlen(msg), 0, (struct sockaddr *)&addr, sizeof addr);
}

void status_send(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    send_message(true, fmt, ap);
    va_end(ap);
}

void status_send_quiet(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    send_message(false, fmt, ap);
    va_end(ap);
}