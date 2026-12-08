/*
 * command.c - Receives cameradata and commands from pi_server.py over a Unix domain socket.
 *
 * Each datagram is exactly one command as text, e.g. "FORWARD",
 * "AUTO ON" or "START B H". The command is parsed straight into a
 * shared command_data_t that the calculation thread reads with
 * command_data_get().
 */
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <pthread.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include "command.h"
#include <stdbool.h>

#define CMD_SOCK_PATH "/tmp/robocab_cmd.sock"   // must match C_SOCK_PATH in pi_server.py

/* Shared between the command thread (writer) and the calculation thread (reader). */
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static command_data_t latest;                    // zeroed: DRIVE_STOP, manual mode
static camera_data_t camera = { .distance_left = -1, .distance_right = -1}; // -1 = no line seen

void command_data_get(command_data_t *out)
{
    pthread_mutex_lock(&lock);
    *out = latest;
    latest.new_mission = 0;    
    latest.new_pose = 0;
    latest.new_pid = 0;
    latest.ping = latest.status = latest.calibrate = latest.speed_change = 0;
    pthread_mutex_unlock(&lock);
}

void camera_data_get(camera_data_t *out)
{
    pthread_mutex_lock(&lock);
    *out = camera;
    camera.action = ROAD_NONE;   // each event is only reported once
    pthread_mutex_unlock(&lock);
}

void command_stop_drive(void)
{
    pthread_mutex_lock(&lock);
    latest.drive = DRIVE_STOP;
    pthread_mutex_unlock(&lock);
}

/* True if cmd starts with prefix. Used so that "START_PREVIOUS B" is never read as
 * "START" with the arguments "_PREVIOUS" and "B" (audit #2). */
static int starts_with(const char *cmd, const char *prefix)
{
    return strncmp(cmd, prefix, strlen(prefix)) == 0;
}

/* Parses one command and updates the shared struct */
static void save_command(const char *cmd)
{
    char start[32], goal[32];
    char start_prev[32], goal_prev[32];
    char pose_prev[32], pose_node[32];
    int kp, kd;

    float left, right;


    pthread_mutex_lock(&lock);
    if      (strcmp(cmd, "FORWARD")  == 0) latest.drive = DRIVE_FORWARD;
    else if (strcmp(cmd, "BACK")     == 0) latest.drive = DRIVE_BACK;
    else if (strcmp(cmd, "LEFT")     == 0) latest.drive = DRIVE_LEFT;
    else if (strcmp(cmd, "RIGHT")    == 0) latest.drive = DRIVE_RIGHT;
    else if (strcmp(cmd, "STOP")     == 0) latest.drive = DRIVE_STOP;
    else if (strcmp(cmd, "AUTO ON")  == 0) { latest.auto_mode = 1; latest.drive = DRIVE_STOP; }
    else if (strcmp(cmd, "AUTO OFF") == 0) { latest.auto_mode = 0; latest.drive = DRIVE_STOP; }
    else if (strcmp(cmd, "ALIVE") == 0) {}           // #18: heartbeat from the GUI, see below
    else if (strcmp(cmd, "PING")       == 0) latest.ping = 1;          // #14
    else if (strcmp(cmd, "STATUS")     == 0) latest.status = 1;
    else if (strcmp(cmd, "KALIBRERA")  == 0) latest.calibrate = 1;
    else if (strcmp(cmd, "SPEED UP")   == 0) latest.speed_change++;
    else if (strcmp(cmd, "SPEED DOWN") == 0) latest.speed_change--;
    else if (sscanf(cmd, "DISTANCE %f %f", &left, &right) == 2) {
    camera.distance_left  = left;
    camera.distance_right = right;
    clock_gettime(CLOCK_MONOTONIC, &camera.timestamp);}

else if (strcmp(cmd, "INTERSECTION LEFT")  == 0) camera.action = INTERSECTION_LEFT;
else if (strcmp(cmd, "INTERSECTION RIGHT") == 0) camera.action = INTERSECTION_RIGHT;
else if (strcmp(cmd, "INTERSECTION BOTH")  == 0) camera.action = INTERSECTION_BOTH;
else if (strcmp(cmd, "STOP_LINE")          == 0) camera.action = STOP;


    else if (starts_with(cmd, "START ") &&
             sscanf(cmd + 6, "%31s %31s", start, goal) == 2) {
        strcpy(latest.start, start);
        strcpy(latest.goal, goal);
        latest.new_mission = 1;
    }
    else if (starts_with(cmd, "START_PREVIOUS ") &&
             sscanf(cmd + 15, "%31s", start_prev) == 1) {      // %31s: a node name, not %f
        strcpy(latest.prev_start, start_prev);
    }
    else if (starts_with(cmd, "GOAL_PREVIOUS ") &&
             sscanf(cmd + 14, "%31s", goal_prev) == 1) {
        strcpy(latest.prev_goal, goal_prev);
    }
    else if (starts_with(cmd, "POSE ") && sscanf(cmd + 5, "%31s %31s", pose_prev, pose_node) == 2){
        strcpy(latest.pose_prev, pose_prev);
        strcpy(latest.pose_node, pose_node);
        latest.new_pose = 1;
    }

    else if (starts_with(cmd, "PID ") &&
             sscanf(cmd + 4, "%d %d", &kp, &kd) == 2 &&
             kp >= 0 && kp <= 255 && kd >= 0 && kd <= 255) {   // must fit in one byte each
        latest.kp = kp;
        latest.kd = kd;
        latest.new_pid = 1;
    }

    // #18: remember when the GUI was last heard from. The camera's messages arrive on
    // the same socket, so they must not count, or a running camera would hide a lost GUI.
    bool from_camera = starts_with(cmd, "DISTANCE ") || starts_with(cmd, "INTERSECTION ") ||
                       strcmp(cmd, "STOP_LINE") == 0;
    
    if (!from_camera) clock_gettime(CLOCK_MONOTONIC, &latest.last_gui);

    pthread_mutex_unlock(&lock);
}

void *command_thread(void *arg)
{
    volatile sig_atomic_t *running = arg;

    int fd = socket(AF_UNIX, SOCK_DGRAM, 0);
    if (fd < 0) { perror("command socket"); return NULL; }

    struct sockaddr_un addr = { .sun_family = AF_UNIX };
    strncpy(addr.sun_path, CMD_SOCK_PATH, sizeof addr.sun_path - 1);

    unlink(CMD_SOCK_PATH);                   // remove old socket file from last run
    if (bind(fd, (struct sockaddr *)&addr, sizeof addr) != 0) {
        perror("command bind");
        close(fd);
        return NULL;
    }

    struct pollfd pfd = { .fd = fd, .events = POLLIN };

    while (*running) {
        int r = poll(&pfd, 1, 500);          // timeout so we notice when running = 0
        if (r < 0) {
            if (errno == EINTR) continue;
            perror("command poll");
            break;
        }
        if (r == 0) continue;                // no command: just wait again

        char buf[64];
        ssize_t n = recv(fd, buf, sizeof buf - 1, 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            perror("command recv");
            break;
        }
        buf[n] = '\0';
        // #23: log commands from the GUI, but not the camera's 15 messages a second or the heartbeat
        if (!starts_with(buf, "DISTANCE ") && strcmp(buf, "ALIVE") != 0)
            printf("[cmd] %s\n", buf);
        save_command(buf);
    }

    close(fd);
    unlink(CMD_SOCK_PATH);
    return NULL;
}
