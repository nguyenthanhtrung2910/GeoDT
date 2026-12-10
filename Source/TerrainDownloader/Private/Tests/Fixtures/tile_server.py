"""Local binary HTTP fixture for GeoSim.Terrain.DownloadTiles; no tile files are written."""
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import os
import time
import threading

attempts = {}
lock = threading.Lock()

class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        with lock:
            attempts[self.path] = attempts.get(self.path, 0) + 1
            attempt = attempts[self.path]
        if self.path.startswith("/slow"):
            time.sleep(2)
        status = 503 if self.path == "/retry" and attempt == 1 else 404 if self.path == "/missing" else 200
        body = bytes([0, 1, 2, 255])
        self.send_response(status)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        try:
            self.wfile.write(body)
        except (BrokenPipeError, ConnectionResetError, ConnectionAbortedError):
            pass

    def log_message(self, *_):
        pass

print("PID=" + str(os.getpid()), flush=True)
ThreadingHTTPServer(("127.0.0.1", 18796), Handler).serve_forever()
