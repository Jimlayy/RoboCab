"""Tests for the intersection events in events.py (audit #31).

update() is fed fake line states frame by frame, and send() is replaced so the
tests can see which events would have been sent to the C program.
"""
from collections import deque

import pytest

import events

DOT = (320, 320)    # any point works: no stop lines are fed, so it's never used
LINE = 40           # px to a line; the value doesn't matter, only None or not


@pytest.fixture
def sent(monkeypatch):
    """Fresh debounce state for every test, and a list that collects every event
    except the per-frame "distance" messages."""
    monkeypatch.setattr(events, "_sides", {"history": deque(maxlen=events.EVENT_FRAMES), "stable": None})
    monkeypatch.setattr(events, "_stop",  {"history": deque(maxlen=events.EVENT_FRAMES), "stable": False})
    calls = []

    def fake_send(event, quiet=False, **data):
        if event != "distance":
            calls.append((event, *data.values()))

    monkeypatch.setattr(events, "send", fake_send)
    return calls


def feed(left, right, frames=events.EVENT_FRAMES):
    """Feed the same line state for a number of frames. None = no line on that side."""
    for _ in range(frames):
        events.update([], left, right, DOT)


def test_both_lines_then_left_gone_sends_left(sent):
    feed(LINE, LINE)
    feed(None, LINE)
    assert sent == [("intersection", "left")]


def test_both_lines_then_both_gone_sends_both(sent):
    feed(LINE, LINE)
    feed(None, None)
    assert sent == [("intersection", "both")]


def test_only_right_line_then_gone_sends_both(sent):
    # The #31 case: arriving at a junction with only one line, e.g. right after a turn.
    # The old code only sent an event when coming from "both lines seen".
    feed(None, LINE)
    feed(None, None)
    assert sent == [("intersection", "both")]


def test_only_left_line_then_gone_sends_both(sent):
    feed(LINE, None)
    feed(None, None)
    assert sent == [("intersection", "both")]


def test_event_is_sent_once_while_the_state_holds(sent):
    feed(LINE, LINE)
    feed(None, LINE, frames=20)
    assert sent == [("intersection", "left")]


def test_lines_appearing_sends_nothing(sent):
    feed(None, None)
    feed(None, LINE)
    feed(LINE, LINE)
    assert sent == []


def test_first_state_after_start_sends_nothing(sent):
    # No earlier state to compare with, so no line can have disappeared.
    feed(None, LINE)
    assert sent == []


def test_single_noisy_frame_sends_nothing(sent):
    feed(LINE, LINE)
    feed(None, LINE, frames=1)                       # one bad frame
    feed(LINE, LINE, frames=events.EVENT_FRAMES)     # back to normal
    assert sent == []