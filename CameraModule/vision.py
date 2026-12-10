"""Image processing for the camera module, without the camera.

Finds the black tape strips, keeps one stable line per strip and measures the
distance to the nearest line on each side. camera.py feeds it frames from the
Raspberry Pi Camera v2, and the tests in tests/ feed it images.
"""
import json
import os

import cv2
import numpy as np
from events import is_horizontal

WIDTH, HEIGHT = 640, 480
DOT_CORDS = (WIDTH//2, 2*HEIGHT//3)

# ---- What counts as tape ----
V_MAX = 100       # brightness (HSV V, 0-255) must be below this -> "black"
S_MAX = 235       # saturation must be below this -> grey/black, not wooden frame or wall
BH_MIN = 115       # pixel must be at least this much darker than its surroundings
BH_KERNEL = 41    # px, must be wider than the tape appears in the image

# ---- What counts as a red projected line (MODE = "red") ----
H_TOL = 12        # hue (0-180) may be at most this far from pure red
S_MIN = 100       # saturation must be above this -> clearly coloured, not white/grey floor
V_MIN = 80        # brightness must be above this -> lit by the projector

# The line type and its thresholds can be changed from the GUI (stream_server.py /tune)
# and are saved here, so the values for a new track survive a restart.
MODE = "tape"     # "tape" = black tape, "red" = red lines from a projector
MODES = {"tape": ("V_MAX", "S_MAX", "BH_MIN"), "red": ("H_TOL", "S_MIN", "V_MIN")}
TUNABLE = MODES["tape"] + MODES["red"]
LIMITS = {"H_TOL": 90}   # hue is 0-180 in OpenCV, so a tolerance above 90 means "any colour"
PARAMS_FILE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "tape_params.json")


def get_params():
    return {"MODE": MODE, **{name: globals()[name] for name in TUNABLE}}


def set_params(**values):
    """Set the mode and/or any thresholds. Numbers are clamped to their range."""
    global MODE
    for name, value in values.items():
        if name == "MODE":
            if value not in MODES:
                raise ValueError(f"MODE must be one of {list(MODES)}")
            MODE = value
        elif name in TUNABLE:
            globals()[name] = max(0, min(LIMITS.get(name, 255), int(value)))


def load_params():
    """Read saved thresholds, if any. Missing or broken file = keep the defaults."""
    try:
        with open(PARAMS_FILE) as f:
            set_params(**json.load(f))
        print("Tejpvärden laddade:", get_params())
    except (OSError, ValueError, TypeError):
        pass


def save_params():
    with open(PARAMS_FILE, "w") as f:
        json.dump(get_params(), f, indent=2)

# ---- What counts as a strip ----
MIN_LENGTH = 20   # px, shorter blobs are discarded
MIN_ASPECT = 2.0  # length / width, a strip must be elongated
MAX_WIDTH = 80    # px, wider blobs are not tape

# ---- Smoothing between frames ----
ALPHA = 0.4       # 0..1, lower = calmer but slower lines
MATCH_DIST = 40   # px, max movement of a line's midpoint between frames
SHOW_AFTER = 3    # a line must be seen in this many frames before it's shown
FORGET_AFTER = 5  # a line is dropped after this many frames without a match

OPEN_K = np.ones((3, 3), np.uint8)
CLOSE_K = cv2.getStructuringElement(cv2.MORPH_RECT, (5, 41))  # joins strips split by glare


def tape_mask(frame):
    """White where the image is a road line: black tape or red projection, depending on MODE."""
    hsv = cv2.cvtColor(cv2.GaussianBlur(frame, (5, 5), 0), cv2.COLOR_BGR2HSV)
    h, s, v = hsv[..., 0], hsv[..., 1], hsv[..., 2]
    if MODE == "red":
        # Red wraps around the hue circle: close to 0 or close to 180.
        red_hue = (h <= H_TOL) | (h >= 180 - H_TOL)
        mask = (red_hue & (s > S_MIN) & (v > V_MIN)).astype(np.uint8) * 255
    else:
        # Black-hat = (closing - image): large where something is darker than its surroundings.
        # Large dark areas (wall, shadows) get low values, narrow dark strips get high values.
        bh_k = cv2.getStructuringElement(cv2.MORPH_RECT, (BH_KERNEL, BH_KERNEL))
        blackhat = cv2.morphologyEx(v, cv2.MORPH_BLACKHAT, bh_k, borderType=cv2.BORDER_REPLICATE)
        mask = ((v < V_MAX) & (s < S_MAX) & (blackhat > BH_MIN)).astype(np.uint8) * 255
    mask = cv2.morphologyEx(mask, cv2.MORPH_OPEN, OPEN_K)    # remove specks
    mask = cv2.morphologyEx(mask, cv2.MORPH_CLOSE, CLOSE_K)  # fill holes and gaps
    return mask


def strip_lines(mask):
    """One centre line per elongated blob. Returns an (N, 4) array of x1, y1, x2, y2."""
    lines = []
    contours, _ = cv2.findContours(mask, cv2.RETR_EXTERNAL, cv2.CHAIN_APPROX_NONE)
    for c in contours:
        _, (w, h), _ = cv2.minAreaRect(c)
        length, width = max(w, h), min(w, h)
        if length < MIN_LENGTH or width > MAX_WIDTH or length < MIN_ASPECT * max(width, 1):
            continue
        vx, vy, x0, y0 = cv2.fitLine(c, cv2.DIST_L2, 0, 0.01, 0.01).ravel()
        t = (c[:, 0, 0] - x0) * vx + (c[:, 0, 1] - y0) * vy  # project points onto the line
        lines.append([x0 + vx * t.min(), y0 + vy * t.min(), x0 + vx * t.max(), y0 + vy * t.max()])
    return np.array(lines, dtype=np.float32).reshape(-1, 4)


class LineSmoother:
    """Matches lines to the previous frame's and low-pass filters their endpoints."""

    def __init__(self):
        self.tracks = []  # each: {"line": array(4), "hits": int, "misses": int}

    def update(self, lines):
        used = set()
        for tr in self.tracks:
            mid = (tr["line"][:2] + tr["line"][2:]) / 2
            best, best_d = None, MATCH_DIST
            for i, l in enumerate(lines):
                d = np.linalg.norm((l[:2] + l[2:]) / 2 - mid)
                if i not in used and d < best_d:
                    best, best_d = i, d
            if best is None:
                tr["misses"] += 1
                continue
            used.add(best)
            l = lines[best]
            if np.dot(l[2:] - l[:2], tr["line"][2:] - tr["line"][:2]) < 0:
                l = l[[2, 3, 0, 1]]  # same direction as the track before averaging
            tr["line"] = (1 - ALPHA) * tr["line"] + ALPHA * l
            tr["hits"] += 1
            tr["misses"] = 0
        self.tracks = [t for t in self.tracks if t["misses"] <= FORGET_AFTER]
        for i, l in enumerate(lines):
            if i not in used:
                self.tracks.append({"line": l.copy(), "hits": 1, "misses": 0})
        shown = [t["line"] for t in self.tracks if t["hits"] >= SHOW_AFTER]
        return np.array(shown, dtype=np.float32).reshape(-1, 4)


def x_at_y(line, y):
    """x where the (infinite) line through (x1, y1)-(x2, y2) crosses height y. Line lenght is controlled in calcDistance"""
    x1, y1, x2, y2 = line
    if y1 == y2:            # horizontal line: crosses every x or none
        return None
    return int(x1 + (y - y1) * (x2 - x1) / (y2 - y1))

def calcdistance(lines):
    """Calculate the distance to the left and right line if any. Return None if a line doesn't exist"""
    min_distance_right = None
    min_distance_left = None
    dot_x, dot_y = DOT_CORDS

    for line in lines:
        x1, y1, x2, y2 = line
        if not min(y1, y2) - 10 <= dot_y <= max(y1, y2) + 10:   # segment doesn't reach the dot's height
            continue
        x = x_at_y(line, dot_y)
        if is_horizontal(line):       # horizontal line, e.g. a stop line
            continue

        distance = dot_x - x
        if distance >= 0:
            if min_distance_left is None or distance < min_distance_left:
                min_distance_left = distance
        else:
            distance = -distance
            if min_distance_right is None or distance < min_distance_right:
                min_distance_right = distance

    return min_distance_left, min_distance_right



SPLIT_LEN = 31    # px, must be longer than the tape is wide in the image

def split_directions(mask):
    """Split the tape mask into vertical-ish and horizontal-ish parts, so a corner
    becomes two straight strips instead of one bent blob."""
    vert_k = cv2.getStructuringElement(cv2.MORPH_RECT, (1, SPLIT_LEN))
    horiz_k = cv2.getStructuringElement(cv2.MORPH_RECT, (SPLIT_LEN, 1))
    vertical = cv2.morphologyEx(mask, cv2.MORPH_OPEN, vert_k)
    horizontal = cv2.morphologyEx(mask, cv2.MORPH_OPEN, horiz_k)
    return vertical, horizontal


def process(frame, smoother):
    mask = tape_mask(frame)
    vertical, horizontal = split_directions(mask)
    raw = np.vstack([strip_lines(vertical), strip_lines(horizontal)])
    lines = smoother.update(raw)
    distance_left, distance_right = calcdistance(lines)
    return mask, lines, distance_left, distance_right


def draw_lines(frame, lines, distance_left, distance_right):
    """Draw detected road lines in red on a copy of the frame."""
    out = frame.copy()
    for x1, y1, x2, y2 in lines.reshape(-1, 4).astype(int):
        cv2.line(out, (x1, y1), (x2, y2), (0, 0, 255), 3)  # BGR: red

    # Draw midpint
    cv2.circle(out, DOT_CORDS, 5, (0, 255, 0), cv2.FILLED)


    # Draw distances and write it to the screen.
    if distance_left is not None:
        cv2.line(out, DOT_CORDS, (DOT_CORDS[0]-distance_left, DOT_CORDS[1]), (255, 0, 0), 2) # BGR: blue
        x = int(DOT_CORDS[0] - distance_left / 2)
        y = DOT_CORDS[1] + 25
        cv2.putText(out, f"{distance_left:.0f}", (x, y),
                    cv2.FONT_HERSHEY_SIMPLEX, 0.3, (255, 0, 0), 2)

    if distance_right is not None:
        cv2.line(out, DOT_CORDS, (DOT_CORDS[0]+distance_right, DOT_CORDS[1]), (255, 0, 0), 2) # BGR: blue
        x = int(DOT_CORDS[0] + distance_right / 2)
        y = DOT_CORDS[1] + 25
        cv2.putText(out, f"{distance_right:.0f}", (x, y),
            cv2.FONT_HERSHEY_SIMPLEX, 0.3, (255, 0, 0), 2)
    return out
