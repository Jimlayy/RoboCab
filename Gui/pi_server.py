"""
pi_server.py  –  runs on the Raspberry Pi

A simple TCP server. It waits for the bridge to connect, reads commands
(one line of text per command, terminated by '\n') and sends back a reply
(also one line of text). Messages from the C program (status.c) are passed
on to the bridge as they arrive.

Start:  python3 pi_server.py
"""

import socket
import time
import os
import threading

HOST = "0.0.0.0"   # listen on all network interfaces (so other computers can reach us)
PORT = 5000        # the port the bridge connects to

led_on = False     # fake state; replace with real GPIO code if you want

C_SOCK_PATH = "/tmp/robocab_cmd.sock"   # must match CMD_SOCK_PATH in command.c

# Datagram socket: each sendto() becomes exactly one message for the C thread,
# so we need no line breaks or buffering on the C side.
c_sock = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)


c_listening = True   # #23: warn once when the C program stops listening, not 3 times a second


def send_to_c(cmd: str) -> bool:
    """Sends a command to the C thread. Returns False if it is not listening."""
    global c_listening
    try:
        c_sock.sendto(cmd.encode("utf-8"), C_SOCK_PATH)
        if not c_listening:
            print("C-programmet lyssnar igen")
            c_listening = True
        return True
    except (FileNotFoundError, ConnectionRefusedError):
        if c_listening:
            print("Varning: C-programmet lyssnar inte på", C_SOCK_PATH)
            c_listening = False
        return False

STATUS_SOCK_PATH = "/tmp/robocab_status.sock"   # must match STATUS_SOCK_PATH in status.c
current_conn = None              # the bridge's connection, or None if no one is connected
conn_lock = threading.Lock()     # replies and status messages must not mix mid-line

def send_to_gui(text: str):
    """Sends one line to the bridge, if one is connected."""
    with conn_lock:
        if current_conn is None:
            return
        try:
            current_conn.sendall((text + "\n").encode("utf-8"))
        except OSError:
            pass

def forward_status():
    """Runs in its own thread: passes every message from the C program on to the GUI (#13)."""
    sock = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
    try:
        os.unlink(STATUS_SOCK_PATH)
    except FileNotFoundError:
        pass
    sock.bind(STATUS_SOCK_PATH)
    os.chmod(STATUS_SOCK_PATH, 0o666)

    while True:
        data = sock.recv(512)
        send_to_gui(data.decode("utf-8", errors="replace"))


def handle_command(cmd: str) -> str:
    """Takes a command as text and returns the reply as text."""
    cmd = cmd.strip().upper()

    match cmd.split():
        case ["TIME"]:
            return "TIME " + time.strftime("%H:%M:%S")
        case ["FORWARD"]:
            send_to_c(cmd)
            return "Skickar kommandot framåt"
        case ["BACK"]:
            send_to_c(cmd)
            return "Skickar kommandot back"
        case ["LEFT"]:
            send_to_c(cmd)
            return "Skickar kommandot vänster"
        case ["RIGHT"]:
            send_to_c(cmd)
            return "Skickar kommandot höger"
        case ["STOP"]:
            send_to_c(cmd)
            return "Skickar kommandot bromsa!"
        case ["AUTO", "ON"]:
            send_to_c(cmd)
            return "Byter till autonomt körläge"
        case ["AUTO", "OFF"]:
            send_to_c(cmd)
            return "Byter till manuellt körläge"
        case ["START", start, goal]:
            send_to_c(cmd)
            return f"SKickar information om upphämtning {start} och avlämning {goal}"
        case ["START_PREVIOUS", node]:
            send_to_c(cmd)
            return f"Upphämtningen ska nås från {node}"
        case ["GOAL_PREVIOUS", node]:
            send_to_c(cmd)
            return f"Avlämningen ska nås från {node}"
        case ["POSE", prev, node]:
            send_to_c(cmd)
            return f"Bilen står vid {node}, kom från {prev}"
        case ["ALIVE"]:
            send_to_c(cmd)
            return None                  # heartbeat (#18): no reply, or the log would fill up
        case ["PID", kp, kd] if kp.isdigit() and kd.isdigit() and int(kp) <= 255 and int(kd) <= 255:
            send_to_c(cmd)
            return f"Skickar PD-parametrar: K_p = {kp}, K_d = {kd}"
        case ["PID", *_]:
            return "PID: ange två heltal 0–255, t.ex. PID 2 1"
        case ["PING"]:
            send_to_c(cmd)
            return "PING skickad, bilen ska svara PONG"
        case ["STATUS"]:
            send_to_c(cmd)
            return "Frågar bilen om status"
        case ["KALIBRERA"]:
            send_to_c(cmd)
            return "Kalibrerar: avståndet just nu blir stoppavståndet för hinder"
        case ["SPEED", "UP" | "DOWN"]:
            send_to_c(cmd)
            return "Ändrar farten"
        case _:
            return "OKÄNT KOMMANDO: " + cmd


def main():
    global current_conn

    # Messages from the C program (#13) are forwarded in their own thread, because
    # they can arrive at any time, not only as replies to commands.
    threading.Thread(target=forward_status, daemon=True).start()


    # 1. Create a TCP socket (AF_INET = IPv4, SOCK_STREAM = TCP)
    server = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    # Lets us restart the server right away without "Address already in use"
    server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    # 2. Bind it to an address + port and start listening
    server.bind((HOST, PORT))
    server.listen()
    print(f"Pi-servern lyssnar på port {PORT} ...")

    while True:
        # 3. Wait until someone (the bridge) connects
        conn, addr = server.accept() # When a new connection is established, the connection and adress is saved.
        print("Ansluten:", addr)
        with conn_lock:
            current_conn = conn

        # makefile lets us read line by line, like from a regular file
        with conn, conn.makefile("r", encoding="utf-8") as reader:
            for line in reader:              # the loop ends when the bridge disconnects
                if line.strip() != "ALIVE":      # don't print the heartbeat 3 times a second
                    print("Fick:", line.strip())
                answer = handle_command(line)
                if answer is not None:
                    send_to_gui(answer)
            with conn_lock:
                current_conn = None

        print("Frånkopplad:", addr)


if __name__ == "__main__":
    main()