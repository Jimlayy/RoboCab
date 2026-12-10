#ifndef STATUS_H
#define STATUS_H

/*
 * status.h - Messages from the C program to the GUI (audit #13).
 *
 * Each message is one line of text, sent as one datagram to pi_server.py, which
 * passes it on to the GUI. The first word says what it is about, e.g.
 * "MISSION DONE H" or "LOST no lines". If pi_server.py isn't running, the message
 * is dropped: the car must never wait for the GUI.
 */

/* Send a message to the GUI and print it in the Pi's log. Works like printf,
 * without the trailing \n. Safe to call from any thread. */
void status_send(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/* Same, but not printed in the log. For frequent messages such as measurements. */
void status_send_quiet(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#endif