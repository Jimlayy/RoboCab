#ifndef COMMAND_H
#define COMMAND_H

#include <time.h>

/* Manual driving commands. DRIVE_STOP is 0, so a zeroed struct means "stand still". */
typedef enum {
    DRIVE_STOP = 0,
    DRIVE_FORWARD,
    DRIVE_BACK,
    DRIVE_LEFT,
    DRIVE_RIGHT
} drive_cmd_t;

typedef enum {
    ROAD_NONE = 0,
    INTERSECTION_BOTH,
    INTERSECTION_RIGHT,
    INTERSECTION_LEFT,
    STOP
} road_events_t;


/* Latest commands from the GUI and camera module. Each command type has its own field,
 * so a new command never overwrites a different one. */
typedef struct {
    drive_cmd_t drive;      // latest manual driving command
    int auto_mode;          // 1 = autonomous, 0 = manual
    char start[32];         // pickup
    char goal[32];          // drop-off
    char prev_start[32];     // Node that make sure the robot makes pickups on the right side of the road
    char prev_goal[32];      // Node that make sure the robot makes drop-offs on the right side of the road
    char pose_prev[32];      // #12: POSE <prev> <node>: the car stands at node, came from prev
    char pose_node[32];
    int  new_pose;           // 1 the first time it is read after a POSE
    int new_mission;        // 1 the first time it is read after a START
    struct timespec last_gui;  // #18: when the last command from the GUI arrived (not camera)
    int  kp, kd;             // #15: PD parameters from the laptop (0..255: one byte each to the steering module)
    int  new_pid;            // 1 the first time it is read after a PID command
    int  ping, status, calibrate; // #14: 1 the first time it is read after PING / STATUS / KALIBRERA
    int  speed_change;            // #14: SPEED UP = +1, SPEED DOWN = -1, summed until read
} command_data_t;

typedef struct {
    float distance_left;
    float distance_right;
    road_events_t action;
    struct timespec timestamp;  // CLOCK_MONOTONIC time the last DISTANCE (= frame) arrived
} camera_data_t;


/* Thread that receives commands from pi_server.py on a Unix domain socket.
 * arg = pointer to the running flag (volatile sig_atomic_t). */
void *command_thread(void *arg);


/* Copies the latest commands into out and clears new_mission. */
void command_data_get(command_data_t *out);

void camera_data_get(camera_data_t *out);

/* #18: forget the latest manual driving command (set it to STOP) */
void command_stop_drive(void);

#endif
