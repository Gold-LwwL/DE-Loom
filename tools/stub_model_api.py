#!/usr/bin/env python3
"""Minimal stub model API for P0.7 Model Gateway validation.

Listens on 127.0.0.1:18080 and answers POST /api/generate with a fixed JSON
suggestion. Used only to prove the gateway transport works; it is NOT a model.
"""
import http.server
import json
import sys
import threading


class Handler(http.server.BaseHTTPRequestHandler):
    def do_POST(self):
        length = int(self.headers.get("Content-Length", 0))
        body = self.rfile.read(length)
        print(f"stub-model: POST {self.path} body={body.decode(errors='replace')}",
              flush=True)
        resp = json.dumps({
            "response": "stub-suggestion: desk state looks normal",
            "model": "stub-local-1",
            "authority": "suggestion-only",
        }).encode()
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(resp)))
        self.end_headers()
        self.wfile.write(resp)

    def log_message(self, *args):
        pass


if __name__ == "__main__":
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 18080
    server = http.server.HTTPServer(("127.0.0.1", port), Handler)
    print(f"stub-model: listening on 127.0.0.1:{port}", flush=True)
    server.serve_forever()
