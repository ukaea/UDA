#!/usr/bin/env python3
"""Local dummy AuthZEN policy decision point (PDP) for UDA TESTPLUGIN::authorise().

Mirrors the request handling of the IMAS AuthZEN reference server
(https://github.com/jholloc/imas_authzen_server), without its Flask dependency:

    POST /access/v1   {"subject":  {"type": "user", "id": <email>},
                       "resource": {"type": "IDS",  "id": <ids>},
                       "action":   {"name": "can_read"},
                       "context":  {...}}                         (context optional)
      -> 200 {"decision": true | false}
      -> 400 with a JSON string message for a malformed or unsupported request

The decision is true only when subject.id equals AUTHZ_ALLOWED_SUBJECT. As in the
reference server, an X-Request-ID header is echoed back.

Stricter than the reference in one way, to catch a client that sends the wrong shape:
subject, resource, action and context must be JSON objects.
"""

import json
import os
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import urlsplit


ALLOWED_SUBJECT = os.environ.get("AUTHZ_ALLOWED_SUBJECT", "alice@example.com")
MAX_BODY = 64 * 1024
ENDPOINT = "/access/v1"


class BadRequest(Exception):
    pass


def evaluate(body):
    if not isinstance(body, dict):
        raise BadRequest("Bad Request: body must be valid JSON")
    subject, resource, action = body.get("subject"), body.get("resource"), body.get("action")
    if subject is None or resource is None or action is None:
        raise BadRequest("Bad Request: 'subject', 'resource', and 'action' are required")
    for name, value in (("subject", subject), ("resource", resource), ("action", action),
                        ("context", body.get("context", {}))):
        if not isinstance(value, dict):
            raise BadRequest(f"Bad Request: '{name}' must be an object")

    missing = [field for field, value in [
        ("subject.type", subject.get("type")),
        ("subject.id", subject.get("id")),
        ("resource.type", resource.get("type")),
        ("action.name", action.get("name")),
    ] if not value]
    if missing:
        raise BadRequest(f"Bad Request: missing required field(s): {', '.join(missing)}")
    if subject["type"] != "user":
        raise BadRequest(f"Bad Request: unsupported subject type '{subject['type']}', expected 'user'")
    if resource["type"] != "IDS":
        raise BadRequest(f"Bad Request: unsupported resource type '{resource['type']}', expected 'IDS'")
    if action["name"] != "can_read":
        raise BadRequest(f"Bad Request: unsupported action '{action['name']}', expected 'can_read'")

    return subject["id"] == ALLOWED_SUBJECT


class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        if urlsplit(self.path).path == "/health":
            self.reply(200, {"status": "ok"})
        else:
            self.reply(404, "Not Found")

    def do_POST(self):
        if urlsplit(self.path).path != ENDPOINT:
            self.reply(404, "Not Found")
            return
        try:
            length = int(self.headers.get("Content-Length", "0"))
            if length <= 0 or length > MAX_BODY:
                raise BadRequest("Bad Request: body must be valid JSON")
            try:
                body = json.loads(self.rfile.read(length))
            except ValueError:
                raise BadRequest("Bad Request: body must be valid JSON")
            decision = evaluate(body)
        except BadRequest as e:
            self.reply(400, str(e))
            return
        self.reply(200, {"decision": decision})

    def reply(self, status, body):
        data = json.dumps(body).encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-store")
        request_id = self.headers.get("X-Request-ID")
        if request_id:
            self.send_header("X-Request-ID", request_id)
        self.end_headers()
        self.wfile.write(data)

    def log_message(self, format, *args):
        # Requests carry token claims; do not log them.
        pass


if __name__ == "__main__":
    host = os.environ.get("AUTHZ_HOST", "127.0.0.1")
    port = int(os.environ.get("AUTHZ_PORT", "8765"))
    with ThreadingHTTPServer((host, port), Handler) as server:
        print(f"Dummy AuthZEN PDP listening on http://{host}:{port}{ENDPOINT}", flush=True)
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            pass
