"""Turns the per-frame line measurements into events and sends them to another
process over a UNIX datagram socket.

An event is only sent when a new state has held for EVENT_FRAMES frames in a row,
so a single noisy frame never triggers a message.

Messages are plain text, one per datagram:
    DISTANCE <left> <right>          (-1 = no line on that side), every frame
    INTERSECTION LEFT|RIGHT|BOTH     a line that was seen is gone
    STOP_LINE                        a line across the road has appeared
"""
import json
import math
import socket
from collections import deque

EVENT_FRAMES = 3                        # a state must hold this many frames before it counts
STOP_MAX_ANGLE = 20                     # degrees from horizontal for a line to count as a stop line
SOCKET_PATH = "/tmp/robocab_cmd.sock" # the receiving process binds to this path


def is_horizontal(line, max_angle=STOP_MAX_ANGLE):
    """True if the line is within max_angle degrees of horizontal "stop" line."""
    x1, y1, x2, y2 = line
    return abs(y2 - y1) <= abs(x2 - x1) * math.tan(math.radians(max_angle))


def has_stop_line(lines, DOT_CORDS):
    """True if a near-horizontal line crosses the road, i.e. passes the dot's x."""
    dot_x, dot_y = DOT_CORDS
    for line in lines:
        x1, y1, x2, y2 = line
        y = (y1+y2)/2
        if is_horizontal(line) and min(x1, x2) <= dot_x <= max(x1, x2) and y > dot_y:
            return True
    return False


_sock = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
_sock.setblocking(False)

_sides = {"history": deque(maxlen=EVENT_FRAMES), "stable": None}   # (left_found, right_found), None = unknown yet
_stop = {"history": deque(maxlen=EVENT_FRAMES), "stable": False}


def debounce(state, value):
    """Feed one frame's value. Returns True on the frame the stable value changes,
    which happens once the new value has been seen EVENT_FRAMES frames in a row."""
    history = state["history"]
    history.append(value)
    full = len(history) == history.maxlen
    if full and value != state["stable"] and all(v == value for v in history):
        state["stable"] = value
        return True
    return False


def send(event, quiet=False, **data):
    msg = " ".join([event] + [str(v) for v in data.values()]).upper()
    try:
        _sock.sendto(msg.encode(), SOCKET_PATH)
    except OSError as e:   # receiver not running, buffer full, etc.
        if not quiet:
            print(f"Could not send {event}: {e}")


def update(lines, distance_left, distance_right, DOT_CORDS):
    """Call once per frame. Sends a message when an intersection or stop line is found."""
    left  = -1 if distance_left  is None else distance_left
    right = -1 if distance_right is None else distance_right
    
    send("distance", quiet=True, left=left, right=right)
    # Intersection: a line that was there before is gone (from any earlier state).
    # Before, this only fired when coming from "both lines seen", so a junction reached
    # with one line (e.g. right after a turn) was missed (audit #31). False events
    # (a line lost in a curve) are filtered out by odometry in the C program.
    previous = _sides["stable"]
    state = (distance_left is not None, distance_right is not None)
    if debounce(_sides, state) and previous is not None:
        lost_left  = previous[0] and not state[0]
        lost_right = previous[1] and not state[1]
        if lost_left or lost_right:
            if state == (False, False):
                side = "both"
            else:
                side = "left" if lost_left else "right"   # the side that opened up
            send("intersection", side=side)

    # Stop line: a line across the road has appeared
    if debounce(_stop, has_stop_line(lines, DOT_CORDS)) and _stop["stable"]:
        send("STOP_LINE")