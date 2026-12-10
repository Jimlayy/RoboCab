
import json
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlparse

import vision
STREAM_PORT = 8000

class FrameBuffer:
    """Håller senaste JPEG-bilden. Varje tittare får alltid den nyaste, ingen kö byggs upp."""
    def __init__(self):
        self.jpeg = None
        self.viewers = 0     # camera.py only encodes the mask while someone watches it
        self.cond = threading.Condition()

    def put(self, jpeg: bytes):
        with self.cond:
            self.jpeg = jpeg
            self.cond.notify_all()

    def get(self) -> bytes:
        with self.cond:
            self.cond.wait(timeout=1.0)
            return self.jpeg


frames = FrameBuffer()   # camera image with the detected lines
masks = FrameBuffer()    # black/white tape mask, for calibration from the GUI

on_expose = None         # camera.py sets this to a function that redoes auto exposure


class StreamHandler(BaseHTTPRequestHandler):
    def do_GET(self):
        url = urlparse(self.path)
        if url.path == "/stream.mjpg":
            self.send_stream(frames)
        elif url.path == "/mask.mjpg":
            masks.viewers += 1
            try:
                self.send_stream(masks)
            finally:
                masks.viewers -= 1
        elif url.path == "/tune":
            # /tune                      -> current values
            # /tune?V_MAX=90&BH_MIN=100  -> change them (live, not saved)
            # /tune?MODE=red             -> switch line type: tape | red
            # /tune?save=1               -> save to tape_params.json
            # /tune?expose=1             -> redo auto exposure for new lighting
            query = {k: v[0] for k, v in parse_qs(url.query).items()}
            try:
                vision.set_params(**{k: v for k, v in query.items()
                                     if k in vision.TUNABLE or k == "MODE"})
            except ValueError as e:
                self.send_error(400, str(e))
                return
            if "save" in query:
                vision.save_params()
            if "expose" in query and on_expose:
                on_expose()
            self.send_json(vision.get_params())
        else:
            self.send_error(404)

    def send_json(self, data):
        body = json.dumps(data).encode()
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Access-Control-Allow-Origin", "*")   # the GUI is opened as a local file
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def send_stream(self, buffer):
        self.send_response(200)
        self.send_header("Cache-Control", "no-cache")
        self.send_header("Content-Type", "multipart/x-mixed-replace; boundary=frame")
        self.end_headers()
        try:
            while True:
                jpeg = buffer.get()
                if jpeg is None:
                    continue
                self.wfile.write(b"--frame\r\nContent-Type: image/jpeg\r\n")
                self.wfile.write(f"Content-Length: {len(jpeg)}\r\n\r\n".encode())
                self.wfile.write(jpeg)
                self.wfile.write(b"\r\n")
        except (BrokenPipeError, ConnectionResetError):
            pass  # webbläsaren stängde fliken

    def log_message(self, *args):
        pass  # tyst, annars loggas varje anslutning

def stream():
    server = ThreadingHTTPServer(("0.0.0.0", STREAM_PORT), StreamHandler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    print(f"Videoström på http://<pi-ip>:{STREAM_PORT}/stream.mjpg")
