/*
 * calculation_thread.c - Decides how the car drives, 20 times a second.
 *
 * Each period: read the latest command (command.c), sensor data (sensor_data.c) and
 * camera data, then
 *   - manual mode: turn the drive command into speed and angle (manual_directive);
 *   - auto mode:   run the mission state machine (auto_step): plan the two legs of a
 *                  mission (start_mission), follow the lane with the PD loop in the
 *                  steering module, detect nodes and turn at them, wait at the pickup.
 * Status and measurements go to the GUI through status.c. On exit the car is stopped.
 */
 
#include <stddef.h>
#include <string.h>
#include <time.h>
#include <stdint.h>
#include "command.h"
#include "sensor_data.h"
#include "packet_handler.h"
#include "calculation_thread.h"
#include "graph.h"
#include "status.h"
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
//#include "graph.h"

#define PERIOD_MS     50     // 20 decisions per second
#define MANUAL_SPEED  100    // speed when driving by hand (your units)
#define MANUAL_ANGLE  250     // steering angle for LEFT/RIGHT

/* ---------- Auto mode tuning (all TODO: measure on the real car) ---------- */
#define AUTO_SPEED          80    // motor speed 0..255 when following the lane
#define SPEED_STEP          10    // #14: SPEED UP / SPEED DOWN changes both speeds by this much
#define MAX_SPEED           125   // #14: the steering module's motor TOP: higher gives no more speed
#define AUTO_TURN_SPEED     60    // motor speed while turning in an intersection
#define AUTO_TURN_ANGLE     300   // servo offset from 1500 while turning (open loop)
#define OBSTACLE_DIST       400   // STEP 1: TODO measure - raw ADC value at the wanted stop distance (higher = closer)
#define LANE_TARGET_PX      150   // wanted px from DOT to the line when only one line is seen
#define CM_PER_PULSE        1.0f  // STEP 1: TODO measure - push the car 100 cm, CM_PER_PULSE = 100 / average pulses
#define NODE_MARGIN_CM      20.0f // start looking for the node this far before the edge ends
#define TURN_MIN_CM         30.0f // drive at least this far in a turn before looking for lines
#define DEFAULT_KP 1      // start low, tune on the car
#define DEFAULT_KD 0
#define MOTOR_RESEND_PERIODS 10   // STEP 1: resend the motor command every 0.5 s in case a packet was lost
#define SENSOR_TIMEOUT_MS   300   // STEP 2: sensor data older than this counts as missing
#define CAMERA_TIMEOUT_MS   300   // STEP 2: no new frame for this long -> treat as no lines

// Nya defines för problem #10

#define EVENT_KEEP_CM       30.0f // STEP 2: a node event stays valid for this much driving
#define CREEP_SPEED         50    // STEP 2: speed when briefly driving straight without lines
#define CREEP_MAX_CM        20.0f // STEP 2: max distance to creep without lines before LOST
#define CREEP_MAX_MS        1000  // STEP 2: same, by time, in case odometry is not counting
#define TURN_MAX_CM         80.0f // STEP 2: a turn longer than this without lines -> LOST
#define TURN_MAX_MS         4000  // STEP 2: same, by time
#define PICKUP_WAIT_MS      3000  // #12: how long the car stands still at the pickup
#define START_POSE_PREV     "A"   // #12: where the car starts. GUI: "Place robot HERE"
#define START_POSE_NODE     "B"   // at B, "Direction ->", so it came from A
#define GUI_TIMEOUT_MS      1000  // #18: no command from the GUI for this long -> manual stop

/* Auto mode is a state machine. One call to auto_step() = one period. */
typedef enum {
    AUTO_IDLE,          // no route: stand still
    AUTO_FOLLOW_LANE,   // drive along an edge, PD on the line distance
    AUTO_AT_NODE,       // node reached (stop line / intersection): decide what to do
    AUTO_TURN,          // drive through the intersection (open loop) until lines are back
    AUTO_AT_PICKUP,     // #12: at the pickup: stand still, then drive leg 2
    AUTO_DONE,           // goal reached: stand still
    AUTO_LOST           // We don't know where we are, stand still and wait for further instruction
} auto_phase_t;

/* Names for the status messages (#13). Must be in the same order as auto_phase_t. */
static const char *const PHASE_NAMES[] = {
    "idle", "follow_lane", "at_node", "turn", "at_pickup", "done", "lost"
};

/* How to leave a node. U-turns are not allowed, so there is none. */
typedef enum { TURN_STRAIGHT, TURN_RIGHT, TURN_LEFT } turn_t;

/* Camera values in the form auto mode uses. Filled from camera_data_t
 * (see command.c) by vision_from_camera() once per period. */
typedef struct {
    bool    has_left, has_right;    // is a line seen on that side?
    int16_t left_px, right_px;      // px from DOT_CORDS to the line
    bool    stop_line;              // set by a "stop_line" event, cleared when read
    bool    intersection;           // set by an "intersection" event, cleared when read
    struct timespec timestamp;      // when the last frame arrived (for delta T)
} vision_data_t;

/* Everything auto mode remembers between periods */
typedef struct {
    auto_phase_t phase;
    car_state_t  car;                 // from_node, to_node, dist_on_edge, route_index
    int          route[MAX_ROUTE + 1]; // +1: the node the car came from is stored first
    int          route_len;
    uint32_t     odo_at_node;         // odometry pulses (average) when from_node was passed
    turn_t       turn;                // turn being made in AUTO_TURN
        bool            ev_pending;     // STEP 2: a node event (stop line / intersection) is waiting
    uint32_t        ev_odo;         // STEP 2: odometry when it arrived
    bool            lines_lost;     // STEP 2: no lines seen since lines_lost_odo / lines_lost_t
    uint32_t        lines_lost_odo;
    struct timespec lines_lost_t;
    struct timespec turn_t;         // STEP 2: when the current turn started
        int             pose_prev, pose_node;  // #12: car stands at pose_node, came from pose_prev
    bool            pose_known;
    int             leg;                   // #12: 1 = to the pickup, 2 = to the drop-off
    int             leg2[MAX_ROUTE + 1];   // #12: planned when the mission starts
    int             leg2_len;
    struct timespec pickup_t;              // #12: when the car stopped at the pickup
} auto_ctx_t;

/* What auto_step decided this period */
typedef struct {
    bool     use_pd;        // true: send the lane error to the PD loop, false: speed/angle directly
    bool     brake;
    uint8_t  speed;
    uint16_t angle;         // 1000..2000, only used when use_pd is false
    int16_t  lane_error;    // only used when use_pd is true
} auto_output_t;

/* #14: settings that can be changed from the GUI while the program runs. Only the
 * calculation thread uses them. They go back to the defines when the program restarts. */
static uint8_t  manual_speed  = MANUAL_SPEED;
static uint8_t  auto_speed    = AUTO_SPEED;
static uint16_t obstacle_dist = OBSTACLE_DIST;

static uint8_t clamp_speed(int v)
{
    return v < 0 ? 0 : v > MAX_SPEED ? MAX_SPEED : (uint8_t)v;
}

/* Translate a manual command into speed and steering angle */
static void manual_directive(drive_cmd_t d, bool* motor_dir, bool* motor_brake, int16_t *speed, int16_t *angle)
{
    switch (d) {
    case DRIVE_FORWARD: *speed =  manual_speed; *angle = 1500; *motor_dir = 1; *motor_brake = 0;            break;
    case DRIVE_BACK:    *speed =  manual_speed; *angle = 1500; *motor_dir = 0; *motor_brake = 0;             break;
    case DRIVE_LEFT:    *speed =  manual_speed; *angle = 1500 - MANUAL_ANGLE; *motor_dir = 1; *motor_brake = 0; break;
    case DRIVE_RIGHT:   *speed =  manual_speed; *angle = 1500 + MANUAL_ANGLE; *motor_dir = 1; *motor_brake = 0; break;
    default:            *speed = 0;             *angle = 1500;     *motor_dir = 1;     *motor_brake = 1;     break;  // STOP
    }
}

/* ms from a to b (b later than a) */
static long ms_between(const struct timespec *a, const struct timespec *b)
{
    return (b->tv_sec - a->tv_sec) * 1000L + (b->tv_nsec - a->tv_nsec) / 1000000L;
}

/* Convert the latest camera data into vision data.
 * events.py sends -1 for a side where no line is seen. The events in cam are
 * already cleared by camera_data_get, so they are only seen for one period. */
static void vision_from_camera(const camera_data_t *cam, const struct timespec *now, vision_data_t *v)
{
    bool fresh = cam->timestamp.tv_sec != 0 && ms_between(&cam->timestamp, now) < CAMERA_TIMEOUT_MS;

    v->has_left  = fresh && cam->distance_left  >= 0;
    v->has_right = fresh && cam->distance_right >= 0;
    v->left_px   = v->has_left  ? (int16_t)cam->distance_left  : 0;
    v->right_px  = v->has_right ? (int16_t)cam->distance_right : 0;

    v->stop_line    = cam->action == STOP;
    v->intersection = cam->action == INTERSECTION_BOTH ||
                      cam->action == INTERSECTION_LEFT ||
                      cam->action == INTERSECTION_RIGHT;

    v->timestamp = cam->timestamp;
}

/* ---------- Auto mode helpers ---------- */

/* Change of heading at node 'via' when coming from 'from' and going to 'to'.
 * N=0, E=1, S=2, W=3, so (out - in) mod 4 is 0 = straight, 1 = right, 3 = left
 * and 2 = back the way we came. Returns -1 if one of the edges does not exist. */
static int heading_change(const graph_t *g, int from, int via, int to)
{
    const edge_t *in  = find_edge(g, from, via);
    const edge_t *out = find_edge(g, via, to);
    if (!in || !out)
        return -1;
    return (out->leaves_as - in->arrives_as + 4) % 4;   // arrival heading, not departure (curves)
}

/* True if the car can drive the whole route: every edge exists and no node
 * makes the car turn back. Checked once when the route is planned. The search
 * already avoids backwards turns, so this is only a final safety check. */
static bool route_valid(const graph_t *g, const int *route, int len)
{
    if (len < 2 || !find_edge(g, route[0], route[1]))
        return false;
    for (int i = 1; i + 1 < len; i++) {
        int h = heading_change(g, route[i - 1], route[i], route[i + 1]);
        if (h < 0 || h == 2)
            return false;
    }
    return true;
}

/* Turn at node 'via' when coming from 'from' and going to 'to'.
 * The route must be valid (checked by route_valid in start_mission). */
static turn_t turn_at(const graph_t *g, int from, int via, int to)
{
    int h = heading_change(g, from, via, to);
    if (h == 1) return TURN_RIGHT;
    if (h == 3) return TURN_LEFT;
    return TURN_STRAIGHT;
}

/* Average of both wheels' pulse counters */
static uint32_t odo_pulses(const sensor_data_t *sd)
{
    return (sd->odo_left_pulse + sd->odo_right_pulse) / 2;
}

/* Lateral error from the camera. 0 = where we want to be, > 0 = too far right
 * (choose the sign so it matches how the PD loop turns the servo).
 * STEP 1: TODO check the sign on the car (audit #21) before changing anything here.
 * Returns false if no line is seen. */
static bool lane_error(const vision_data_t *v, int16_t *error)
{
    if (v->has_left && v->has_right)        // both lines: stay in the middle
        *error = (int16_t)((v->left_px - v->right_px) / 2);
    else if (v->has_right)                  // only right line: keep LANE_TARGET_PX to it
        *error = (int16_t)(LANE_TARGET_PX - v->right_px);
    else if (v->has_left)                   // only left line
        *error = (int16_t)(v->left_px - LANE_TARGET_PX);
    else
        return false;
    return true;
}

/* True while the car is driving a mission (not standing idle, done or lost) */
static bool mission_running(const auto_ctx_t *ac)
{
    return ac->phase == AUTO_FOLLOW_LANE || ac->phase == AUTO_AT_NODE ||
           ac->phase == AUTO_TURN        || ac->phase == AUTO_AT_PICKUP;
}

/* #13: send a route to the GUI by node names, e.g. "ROUTE LEG1 B C F" */
static void send_route(const char *label, const graph_t *g, const int *r, int n)
{
    char names[128];
    int k = 0;
    for (int i = 1; i < n && k + 2 < (int)sizeof names; i++) {   // r[0] is the node the car came from
        names[k++] = ' ';
        names[k++] = g->nodes[r[i]].name;
    }
    names[k] = '\0';
    status_send("%s%s", label, names);
}

/* #12: plan one leg. The car stands at 'node', having come from 'prev', and must reach
 * 'goal' arriving from 'goal_prev'. The route is written as [prev, node, ..., goal]: with
 * prev first, AUTO_AT_NODE picks the first turn the same way as at any other node.
 * Returns the route length (2 = already there), or -1 if there is no allowed route. */
static int plan_leg(const graph_t *g, int prev, int node, int goal, int goal_prev, int *r)
{
    if (prev == NO_NODE || node == NO_NODE || goal == NO_NODE) return -1;
    int n = shortest_path_no_uturn(g, prev, node, goal, goal_prev, r + 1);
    if (n < 0) return -1;
    r[0] = prev;
    return route_valid(g, r, n + 1) ? n + 1 : -1;
}

static void begin_route(auto_ctx_t *ac, const sensor_data_t *sd)
{
    ac->car.route_index  = 0;
    ac->car.from_node    = ac->route[0];    // where the car came from
    ac->car.to_node      = ac->route[1];    // where the car stands now
    ac->car.dist_on_edge = 0;
    ac->odo_at_node      = odo_pulses(sd);
    ac->phase            = AUTO_AT_NODE;    // next period: pick the first turn, or finish at once
}



/* New START: plan both legs and start driving. #12: leg 1 starts where the car
 * actually is, so the car drives to the pickup first. Nothing changes if refused. */
static void start_mission(auto_ctx_t *ac, const graph_t *g, const command_data_t *cmd,
                          const sensor_data_t *sd)
{
    if (mission_running(ac)) {                  // #30: one mission at a time
        status_send("MISSION REFUSED a mission is already running");
        return;
    }
    if (!ac->pose_known) {
        status_send("MISSION REFUSED position unknown, send POSE first");
        return;
    }

    int pickup      = node_from_name(g, cmd->start);
    int pickup_prev = node_from_name(g, cmd->prev_start);   // arrive at the pickup from here
    int drop        = node_from_name(g, cmd->goal);
    int drop_prev   = node_from_name(g, cmd->prev_goal);    // arrive at the drop-off from here
    if (pickup == NO_NODE || drop == NO_NODE) {
        status_send("MISSION REFUSED unknown pickup or drop-off");
        return;
    }
    if (!find_edge(g, pickup_prev, pickup) || !find_edge(g, drop_prev, drop)) {
        status_send("MISSION REFUSED missing or wrong arrival direction");
        return;
    }

    static int leg1[MAX_ROUTE + 1];             // static: too big for the thread stack
    int n1 = plan_leg(g, ac->pose_prev, ac->pose_node, pickup, pickup_prev, leg1);
    if (n1 < 0) {
        status_send("MISSION REFUSED no route to the pickup");
        return;
    }
    // Leg 2 starts where leg 1 ends: at the pickup, having come from the node before it
    int n2 = plan_leg(g, leg1[n1 - 2], leg1[n1 - 1], drop, drop_prev, ac->leg2);
    if (n2 < 0) {
        status_send("MISSION REFUSED no route from the pickup to the drop-off");
        return;
    }

    memcpy(ac->route, leg1, (size_t)n1 * sizeof leg1[0]);
    ac->route_len = n1;
    ac->leg2_len  = n2;
    ac->leg       = 1;
    status_send("MISSION ACCEPTED");
    send_route("ROUTE LEG1", g, ac->route, n1);
    send_route("ROUTE LEG2", g, ac->leg2, n2);
    begin_route(ac, sd);
}

static void set_pose(auto_ctx_t *ac, const graph_t *g, const command_data_t *cmd)
{
    if (mission_running(ac)) {
        status_send("POSE REFUSED a mission is running");
        return;
    }
    int prev = node_from_name(g, cmd->pose_prev);
    int node = node_from_name(g, cmd->pose_node);
    if (!find_edge(g, prev, node)) {
        status_send("POSE REFUSED %s-%s is not a road", cmd->pose_prev, cmd->pose_node);
        return;
    }
    ac->pose_prev = prev;
    ac->pose_node = node;
    ac->pose_known = true;
    if (ac->phase == AUTO_LOST) ac->phase = AUTO_IDLE;
    status_send("POSE SET at %c, came from %c", g->nodes[node].name, g->nodes[prev].name);
}

/* The car has passed to_node: move one step along the route */
static void advance_route(auto_ctx_t *ac, const sensor_data_t *sd)
{
    ac->car.route_index++;
    ac->car.from_node    = ac->route[ac->car.route_index];
    ac->car.to_node      = (ac->car.route_index + 1 < ac->route_len)
                           ? ac->route[ac->car.route_index + 1] : NO_NODE;
    ac->car.dist_on_edge = 0;
    ac->odo_at_node      = odo_pulses(sd);
    ac->ev_pending = false;         // STEP 2: events belong to the edge we just left
    ac->lines_lost = false;
}

/* Servo and motor while driving through an intersection */
static void turn_output(const auto_ctx_t *ac, auto_output_t *out)
{
    out->use_pd = false;
    out->brake  = false;
    out->speed  = AUTO_TURN_SPEED;
    if      (ac->turn == TURN_LEFT)  out->angle = 1500 - AUTO_TURN_ANGLE;
    else if (ac->turn == TURN_RIGHT) out->angle = 1500 + AUTO_TURN_ANGLE;
    else                             out->angle = 1500;
}

static void finish_leg(auto_ctx_t *ac, const graph_t *g, const struct timespec *now) 
{
    // The car now stands at the end of the route, having come from the node before it
    ac->pose_prev = ac->route[ac->route_len - 2];
    ac->pose_node = ac->route[ac->route_len - 1];
    ac->pose_known = true;

    if (ac->leg == 1) {
        ac->phase = AUTO_AT_PICKUP;
        ac->pickup_t = *now;
        status_send("MISSION PICKUP %c", g->nodes[ac->pose_node].name);
    } else {
        ac->phase = AUTO_DONE;
        status_send("MISSION DONE %c", g->nodes[ac->pose_node].name);
    }
}

/* STEP 2: node reached: step along the route and start the turn in the same period
 * (no extra stop at every node), or finish if it was the goal. */
static void enter_node(auto_ctx_t *ac, const graph_t *g, const sensor_data_t *sd,
                       const struct timespec *now, auto_output_t *out)
{
    advance_route(ac, sd);  // from_node is now the node we are at
    status_send("NODE %c", g->nodes[ac->car.from_node].name);   // #13: where the car is
    if (ac->car.to_node == NO_NODE) {   // end of the route: pickup or drop-off
        finish_leg(ac, g, now);
        return;                         // out stays "stand still"
    }
    ac->turn   = turn_at(g, ac->route[ac->car.route_index - 1],
                         ac->car.from_node, ac->car.to_node);
    ac->turn_t = *now;
    ac->phase  = AUTO_TURN;
    turn_output(ac, out);
}

static void go_lost(auto_ctx_t *ac, const char *why)
{
    ac->phase = AUTO_LOST;              // TODO (#13): tell the GUI
    ac->pose_known = false;             // #12: needs a POSE before the next mission
    status_send("LOST: %s", why);
}

/* One period of auto mode: update the state and decide what to send */
static void auto_step(auto_ctx_t *ac, const graph_t *g, const sensor_data_t *sd,
                      vision_data_t *v, const struct timespec *now, auto_output_t *out)
{
    // Default: stand still
    *out = (auto_output_t){ .use_pd = false, .brake = true, .speed = 0, .angle = 1500 };

    uint32_t odo = odo_pulses(sd);
    ac->car.dist_on_edge = (odo - ac->odo_at_node) * CM_PER_PULSE;
    bool lines = v->has_left || v->has_right;

    switch (ac->phase) {
    case AUTO_IDLE:
    case AUTO_DONE:
    case AUTO_LOST:
        break;

    case AUTO_FOLLOW_LANE: {
        const edge_t *e = find_edge(g, ac->car.from_node, ac->car.to_node);
        if (!e) { go_lost(ac, "edge not in map"); break; }      // route_valid should prevent this
        bool near_node = ac->car.dist_on_edge > e->length - NODE_MARGIN_CM;

        // STEP 2 (#10): keep a node event for EVENT_KEEP_CM of driving instead of one
        // period. Events far from any node (e.g. a false "intersection" in a curve)
        // expire by themselves before the odometry window opens.
        if (v->stop_line || v->intersection) { ac->ev_pending = true; ac->ev_odo = odo; }
        if (ac->ev_pending && (odo - ac->ev_odo) * CM_PER_PULSE > EVENT_KEEP_CM)
            ac->ev_pending = false;

        // Node reached: odometry says we're near it, and either the camera reported it,
        // or both lines are gone (an intersection the camera didn't report, #31).
        if (near_node && (ac->ev_pending || !lines)) {
            enter_node(ac, g, sd, now, out);
            break;
        }

        int16_t err;
        if (lane_error(v, &err)) {
            ac->lines_lost  = false;
            out->use_pd     = true;
            out->brake      = false;
            out->speed      = auto_speed;
            out->lane_error = err;
            break;
        }

        // STEP 2 (#10): no lines and not near a node (a gap in the tape, a few bad frames):
        // creep straight a short way, then give up. Limited by both distance and time,
        // so a dead odometry can't make it creep forever.
        if (!ac->lines_lost) {
            ac->lines_lost     = true;
            ac->lines_lost_odo = odo;
            ac->lines_lost_t   = *now;
        }
        if ((odo - ac->lines_lost_odo) * CM_PER_PULSE < CREEP_MAX_CM &&
            ms_between(&ac->lines_lost_t, now) < CREEP_MAX_MS) {
            out->brake = false;
            out->speed = CREEP_SPEED;
            out->angle = 1500;
        } else {
            go_lost(ac, "no lines");
        }
        break;
    }

    case AUTO_AT_NODE:                      // kept for step 3 (#12), which enters a route here
        enter_node(ac, g, sd, now, out);
        break;
    

    case AUTO_AT_PICKUP:                    // #12: stand still, then drive leg 2
        if (ms_between(&ac->pickup_t, now) >= PICKUP_WAIT_MS) {
            memcpy(ac->route, ac->leg2, (size_t)ac->leg2_len * sizeof ac->leg2[0]);
            ac->route_len = ac->leg2_len;
            ac->leg = 2;
            begin_route(ac, sd);
        }
        break;

    case AUTO_TURN:
        turn_output(ac, out);
        // Turn is done when we have driven a bit and see lines again
        if (ac->car.dist_on_edge > TURN_MIN_CM && lines) {
            ac->phase = AUTO_FOLLOW_LANE;
        } else if (ac->car.dist_on_edge > TURN_MAX_CM ||          // STEP 2: never turn forever
                   ms_between(&ac->turn_t, now) > TURN_MAX_MS) {
            go_lost(ac, "no lines after turn");
            *out = (auto_output_t){ .use_pd = false, .brake = true, .speed = 0, .angle = 1500 };
        }
        break;
    }

    if (sd->distance > obstacle_dist) {       // obstacle ahead (requirement 23) overrides everything
        out->use_pd = false;
        out->brake  = true;
        out->speed  = 0;
    }
}

/* Sleep until the next period starts (fixed rate, no drift) */
static void wait_next_period(struct timespec *next)
{
    next->tv_nsec += PERIOD_MS * 1000000L;
    if (next->tv_nsec >= 1000000000L) {
        next->tv_sec++; next->tv_nsec -= 1000000000L; }
    clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, next, NULL);
}

void *calculation_thread(void *ctx)
{
    //context need from main
    calc_args_t *a = ctx;
    //data acquired from sensors
    command_data_t cmd;
    sensor_data_t  sd = {0};
    camera_data_t  cam;
    vision_data_t  vd = {0};
    //parameters to send to the steering module. Angle is 1000 to 2000 where 1500 is middle.
    bool direction, brake;
    int16_t speed, angle;

    static graph_t graph;       // static: too big for the thread stack
    static auto_ctx_t ac;       // zeroed: AUTO_IDLE
    auto_output_t out;
    if (construct_graph(&graph) != 0) return NULL;

    // #12: where the car starts (changed later with the POSE command)
    ac.pose_prev  = node_from_name(&graph, START_POSE_PREV);
    ac.pose_node  = node_from_name(&graph, START_POSE_NODE);
    ac.pose_known = true;

    // STEP 1: what the motor was last told, so the PD branch knows when to
    // send a motor command (-1 = unknown, forces a send). Audit #7.
    
    int last_brake = -1, last_speed = -1;
    int prev_auto  = 0;          // STEP 1: auto_mode last period, to detect entering auto (#6)
    bool prev_obstacle = false;  // #16: obstacle seen last period, to report changes only
    bool prev_gui_alive = false; // #18: GUI heard from last period, to report changes only
    uint8_t kp = DEFAULT_KP, kd = DEFAULT_KD;   // #15: current PD parameters, changed with PID
    
    struct timespec last_frame = {0};   // STEP 2 (#22): frame the last PD packet was based on
    // get the current time and set the clock to it
    struct timespec next;
    clock_gettime(CLOCK_MONOTONIC, &next);

    while (*a->running) {
        command_data_get(&cmd);
        struct timespec now;
        clock_gettime(CLOCK_MONOTONIC, &now);
        bool sensor_ok = get_sensor_data(&sd) == 0 && ms_between(&sd.timestamp, &now) < SENSOR_TIMEOUT_MS;
        // #16: one obstacle check for both modes. The GUI is told when it changes.
        bool obstacle = sensor_ok && sd.distance > obstacle_dist;
        if (obstacle != prev_obstacle) {
            if (obstacle)
                status_send("OBSTACLE ahead, stopping");
            else
                status_send("OBSTACLE clear");
            prev_obstacle = obstacle;
        }
        camera_data_get(&cam);
        vision_from_camera(&cam, &now, &vd);

        static int period = 0;
        if (++period % 10 == 0)          // #13: measurements to the GUI, twice a second
            status_send_quiet("SENSOR dist=%u odo=%lu/%lu left=%.0f right=%.0f sensor=%s mode=%s phase=%s",
                              (unsigned)sd.distance,
                              (unsigned long)sd.odo_left_pulse, (unsigned long)sd.odo_right_pulse,
                              cam.distance_left, cam.distance_right,
                              sensor_ok ? "ok" : "missing",
                              cmd.auto_mode ? "auto" : "manual",
                              PHASE_NAMES[ac.phase]);
        if (cam.action != ROAD_NONE)
            printf("[camera] event %d\n", cam.action);

        if (cmd.new_pose)                            // #12: the car was placed by hand
            set_pose(&ac, &graph, &cmd);

        if (cmd.new_pid) {                           // #15: new PD parameters from the laptop
            kp = (uint8_t)cmd.kp;
            kd = (uint8_t)cmd.kd;
            send_pid_params(a->steering_fd, kp, kd); // used from the next PD packet
            status_send("PID SET kp=%u kd=%u", (unsigned)kp, (unsigned)kd);
        }
                // #14: the GUI's buttons
        if (cmd.ping)                                // proves the whole chain works, C program included
            status_send("PONG");
        if (cmd.speed_change) {
            manual_speed = clamp_speed(manual_speed + SPEED_STEP * cmd.speed_change);
            auto_speed   = clamp_speed(auto_speed   + SPEED_STEP * cmd.speed_change);
            status_send("SPEED manual=%u auto=%u (max %d)",
                        (unsigned)manual_speed, (unsigned)auto_speed, MAX_SPEED);
        }
        if (cmd.calibrate) {                         // an object is held at the wanted stop distance
            if (sensor_ok) {
                obstacle_dist = sd.distance;
                status_send("CALIBRATED obstacle distance=%u", (unsigned)obstacle_dist);
            } else {
                status_send("CALIBRATE FAILED no sensor data");
            }
        }
        if (cmd.status) {
            char pos[24] = "unknown";
            if (mission_running(&ac) && ac.car.to_node != NO_NODE)
                snprintf(pos, sizeof pos, "%c->%c",
                         graph.nodes[ac.car.from_node].name, graph.nodes[ac.car.to_node].name);
            else if (ac.pose_known)
                snprintf(pos, sizeof pos, "%c(from %c)",
                         graph.nodes[ac.pose_node].name, graph.nodes[ac.pose_prev].name);
            status_send("STATUS mode=%s phase=%s pos=%s kp=%u kd=%u speed=%u/%u obstacle_dist=%u sensor=%s",
                        cmd.auto_mode ? "auto" : "manual", PHASE_NAMES[ac.phase], pos,
                        (unsigned)kp, (unsigned)kd, (unsigned)manual_speed, (unsigned)auto_speed,
                        (unsigned)obstacle_dist, sensor_ok ? "ok" : "missing");
        }

        // #20: leaving auto mode ends the mission, so switching back doesn't resume it
        if (prev_auto && !cmd.auto_mode && mission_running(&ac)) {
            if (ac.phase != AUTO_AT_PICKUP)
                ac.pose_known = false;               // stopped somewhere along a road
            ac.phase     = AUTO_IDLE;
            ac.route_len = 0;
            status_send("MISSION CANCELLED switched to manual");
        }

        if (!cmd.auto_mode) {
            // #18: no word from the GUI (laptop gone, wifi lost): stop, and forget the
            // latched command so the car doesn't drive off again when the GUI comes back
            bool gui_alive = cmd.last_gui.tv_sec != 0 &&
                             ms_between(&cmd.last_gui, &now) < GUI_TIMEOUT_MS;
            if (!gui_alive && cmd.drive != DRIVE_STOP) {
                command_stop_drive();
                cmd.drive = DRIVE_STOP;
            }
            if (gui_alive != prev_gui_alive) {
                if (gui_alive)
                    status_send("GUI connected");
                else
                    status_send("GUI LOST, stopping");
                prev_gui_alive = gui_alive;
            }
            if (cmd.new_mission)                     // #19: don't drop an order silently
                status_send("MISSION REFUSED manual mode");
            if (cmd.drive != DRIVE_STOP && ac.pose_known) {   // #12: moved by hand
                ac.pose_known = false;
                status_send("POSE UNKNOWN after manual driving, send POSE");
            }
            manual_directive(cmd.drive, &direction, &brake, &speed, &angle);
            // #16: obstacle stop in manual mode too (req 12, 23). Only driving forward is
            // blocked (FORWARD, LEFT, RIGHT), so the car can still back away from it.
            if (obstacle && direction && speed > 0) {
                brake = 1;
                speed = 0;
            }
            send_manual_steering(a->steering_fd, direction, brake, speed, angle);
            last_brake = brake;                          // STEP 1: the manual packet also sets the motor
            last_speed = speed;
            last_frame = (struct timespec){0};
        } else {
            // STEP 1 (#6): K_p/K_d start at 0 in the steering module. Send them every
            // time auto mode is entered, so a steering module reset between runs gets them too.
            if (!prev_auto)
                send_pid_params(a->steering_fd, kp, kd);

            if (cmd.new_mission)
                start_mission(&ac, &graph, &cmd, &sd);

            auto_step(&ac, &graph, &sd, &vd, &now, &out);

            if (!sensor_ok) { // No obstacle check possible -> stand still
                out.use_pd = false;
                out.brake  = true;
                out.speed  = 0;
            }

            if (out.use_pd) {
                // STEP 1 (#7): PD packets only steer, so release the brake and set the speed
                // with a separate motor-only packet whenever they change (also restarts the
                // car after an obstacle, req 24). Resent now and then in case one was lost.
                if (out.brake != last_brake || out.speed != last_speed ||
                    period % MOTOR_RESEND_PERIODS == 0) {
                    send_motor(a->steering_fd, 1, out.brake, out.speed);
                    last_brake = out.brake;
                    last_speed = out.speed;
                }
                // STEP 1 (#5): packet format now matches the steering module (ID 2, 7 bytes).
                // measured = lane error, wanted = 0.
                                // STEP 2 (#22): one PD packet per new camera frame, dt = real time between frames
                bool new_frame = vd.timestamp.tv_sec  != last_frame.tv_sec ||
                                 vd.timestamp.tv_nsec != last_frame.tv_nsec;
                if (new_frame) {
                    long dt = (last_frame.tv_sec == 0) ? PERIOD_MS
                                                       : ms_between(&last_frame, &vd.timestamp);
                    if (dt < 1)   dt = 1;
                    if (dt > 100) dt = 100;          // the steering module's LUT ends at 100 ms
                    send_pid_data(a->steering_fd, (uint8_t)dt, 0 /* LINE_DISTANCE */, out.lane_error, 0);
                    last_frame = vd.timestamp;
                }
            } else {
                send_manual_steering(a->steering_fd, 1, out.brake, out.speed, out.angle);
                last_brake = out.brake;                  // STEP 1: keep track of what the motor was told
                last_speed = out.speed;
                last_frame = (struct timespec){0};
            }
        }
        prev_auto = cmd.auto_mode;                       // STEP 1

        wait_next_period(&next);
    }

    send_manual_steering(a->steering_fd, 1, 1, 0, 1500);    // leave the car standing still
    return NULL;
}