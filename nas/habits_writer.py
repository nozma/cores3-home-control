"""Private loopback adapter in the trusted relay's network namespace."""
import hmac
import http.client
from http.server import BaseHTTPRequestHandler, HTTPServer
import os
from pathlib import Path
import re
import ssl
import time
import uuid

AVATAR = '/habits/v1/avatar'
ROUTE = '/habits/v1/publish'


class Writer(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def setup(self):
        self.request.settimeout(6)
        super().setup()

    def reply(self, code):
        self.send_response(code)
        self.send_header('Content-Length', '0')
        self.send_header('Cache-Control', 'no-store')
        self.end_headers()

    def send_error(self, code, *args, **kwargs):
        self.reply(code)

    def do_POST(self):
        if self.path not in (ROUTE, AVATAR):
            return self.reply(404)
        who = self.headers.get_all('Tailscale-User-Login', [])
        if len(who) != 1 or not hmac.compare_digest(who[0].encode(), self.server.login):
            return self.reply(403)
        if self.headers.get_all('X-CoreS3-Execute') != ['yes']:
            return self.reply(400)
        ids = self.headers.get_all('Idempotency-Key', [])
        try:
            if len(ids) != 1 or uuid.UUID(ids[0]).version != 4:
                return self.reply(400)
            key = str(uuid.UUID(ids[0]))
        except ValueError:
            return self.reply(400)
        avatar = self.path == AVATAR
        mime = 'application/octet-stream' if avatar else 'application/json'
        if 'Transfer-Encoding' in self.headers or self.headers.get_content_type() != mime:
            return self.reply(400)
        lengths = self.headers.get_all('Content-Length', [])
        if len(lengths) != 1 or not re.fullmatch('[0-9]{1,5}', lengths[0]):
            return self.reply(411)
        n = int(lengths[0])
        if not (n == 43200 if avatar else 0 < n <= 4096):
            return self.reply(413)
        data = self.rfile.read(n)
        if len(data) != n:
            return self.reply(400)
        now = time.monotonic()
        seen = self.server.seen
        for k in list(seen):
            if seen[k] <= now:
                del seen[k]
        if key in seen:
            return self.reply(409)
        if len(seen) >= 512:
            return self.reply(429)
        status = self.server.publish(self.path, mime, data)
        if status == 200:
            seen[key] = now + 600
        self.reply(status)


def main():
    host = os.environ['HABITS_TARGET']
    port = int(os.environ['HABITS_PORT'])
    ca = ssl.create_default_context(cafile='/run/habits/ca.pem')
    token = Path('/run/habits/writer').read_text().strip()
    login = Path('/run/habits/login').read_bytes().strip()
    if not login or not re.fullmatch('[A-Za-z0-9_-]{32,128}', token):
        raise SystemExit('Missing writer configuration')

    def publish(route, mime, body):
        conn = http.client.HTTPSConnection(host, port, timeout=6, context=ca)
        try:
            conn.request('POST', route, body, {'Authorization': 'Bearer '+token,
                                                'Content-Type': mime})
            return conn.getresponse().status
        except (OSError, http.client.HTTPException):
            return 502
        finally:
            conn.close()

    with HTTPServer(('127.0.0.1', 18084), Writer) as server:
        server.login = login
        server.seen = {}
        server.publish = publish
        server.serve_forever()


if __name__ == '__main__':
    main()
