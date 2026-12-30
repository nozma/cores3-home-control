"""Publish an atomic snapshot via stdin, or serve it over authenticated HTTPS."""
from datetime import datetime, timedelta, timezone
from http.server import BaseHTTPRequestHandler, HTTPServer
import hashlib
import hmac
import json
import os
from pathlib import Path
import re
import secrets
import ssl
import sys
import tempfile

JST = timezone(timedelta(hours=9))
LIMIT = 4096
KEYS = ('cleaning', 'exercise', 'duolingo')
ROUTE = '/habits/v1/today'
AVATAR = '/habits/v1/avatar'
PIXELS = 120 * 120 * 3
PUBLISH = '/habits/v1/publish'


def check(ok):
    if not ok:
        raise ValueError('invalid input')


def text(value):
    check(isinstance(value, str) and len(value.encode()) <= 192)
    check(all(c.isprintable() or c == '　' for c in value))
    check(all(ord(c) <= 65535 for c in value))
    return value


def unique(items):
    result = {}
    for k, v in items:
        check(k not in result)
        result[k] = v
    return result


def normalize(raw, now, *, publishing):
    check(0 < len(raw) <= LIMIT)
    data = json.loads(raw.decode('utf-8'), object_pairs_hook=unique)
    check(isinstance(data, dict) and data['date'] == now.date().isoformat())
    check(isinstance(data['habits'], list) and len(data['habits']) == 3)
    rows = {}
    for item in data['habits']:
        key = item['key']
        check(key in KEYS and key not in rows)
        check(item['state'] in ('done', 'pending', 'rest', 'skipped'))
        rows[key] = dict(key=key, state=item['state'], detail=text(item.get('detail', '')))
    upcoming = data['next']
    if upcoming is not None:
        check(re.fullmatch(r'(?:[01][0-9]|2[0-3]):[0-5][0-9]', upcoming['time']))
        label = text(upcoming['label'])
        check(label.strip())
        upcoming = dict(time=upcoming['time'], label=label)
    stamp = data.get('updated_at') if publishing else data['updated_at']
    if publishing and 'updated_at' not in data:
        updated = now.replace(microsecond=0)
    else:
        check(re.fullmatch(r'[0-9]{4}-[0-9]{2}-[0-9]{2}T[0-9]{2}:[0-9]{2}:[0-9]{2}(Z|[+-](?:0[0-9]|1[0-3]):[0-5][0-9]|[+-]14:00)', stamp))
        updated = datetime.fromisoformat(stamp.replace('Z', '+00:00')).astimezone(JST)
        check(updated.date() == now.date() and updated <= now + timedelta(seconds=60))
    safe = dict(date=data['date'], habits=[rows[k] for k in KEYS], next=upcoming,
                updated_at=updated.isoformat())
    result = json.dumps(safe, separators=(',', ':'), ensure_ascii=False).encode()
    check(len(result) <= LIMIT)
    return result


def read(path):
    with path.open('rb') as f:
        return f.read(LIMIT + 1)


def publish(path, raw, now):
    import fcntl
    payload = normalize(raw, now, publishing=True)
    with path.with_suffix('.lock').open('a') as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        try:
            previous = json.loads(read(path))
        except (FileNotFoundError, ValueError):
            previous = {}
        if isinstance(previous, dict) and previous.get('date') == now.date().isoformat():
            check(json.loads(payload)['updated_at'] >= previous.get('updated_at', ''))
        replace_file(path, payload)


def replace_file(path, payload):
    with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as f:
        tmp = Path(f.name)
        try:
            f.write(payload)
            f.flush()
            os.fsync(f.fileno())
            f.close()
            os.replace(tmp, path)
        finally:
            tmp.unlink(missing_ok=True)


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def reply(self, code, payload=b'', tag=None):
        self.send_response(code)
        if tag:
            self.send_header('ETag', tag)
        if code != 304:
            self.send_header('Content-Type', 'application/octet-stream' if tag else 'application/json; charset=utf-8')
            self.send_header('Content-Length', str(len(payload)))
        self.send_header('Cache-Control', 'no-store')
        self.end_headers()
        self.wfile.write(payload)

    def authorized(self, expected):
        auth = self.headers.get_all('Authorization', [])
        return len(auth) == 1 and hmac.compare_digest(auth[0].encode(), expected)

    def do_POST(self):
        if self.path not in (PUBLISH, AVATAR) or not self.server.writer:
            return self.reply(404)
        if not self.authorized(self.server.writer):
            return self.reply(401)
        avatar = self.path == AVATAR
        if self.headers.get_content_type() != ('application/octet-stream' if avatar else 'application/json'):
            return self.reply(415)
        lengths = self.headers.get_all('Content-Length', [])
        if ('Transfer-Encoding' in self.headers or len(lengths) != 1
                or not re.fullmatch('[0-9]{1,10}', lengths[0])):
            return self.reply(411)
        length = int(lengths[0])
        if (length != PIXELS if avatar else length > LIMIT):
            return self.reply(413)
        try:
            body = self.rfile.read(length)
            check(len(body) == length)
            if avatar:
                replace_file(self.server.snapshot.with_name('avatar.rgb'), body)
            else:
                publish(self.server.snapshot, body, datetime.now(JST))
        except (ValueError, KeyError, TypeError, RecursionError, OverflowError):
            return self.reply(400)
        except OSError:
            return self.reply(503)
        self.reply(200)

    def do_GET(self):
        if self.path not in (ROUTE, AVATAR):
            return self.reply(404)
        if not self.authorized(self.server.auth):
            return self.reply(401)
        try:
            if self.path == AVATAR:
                with self.server.snapshot.with_name('avatar.rgb').open('rb') as image:
                    pixels = image.read(PIXELS + 1)
                check(len(pixels) == PIXELS)
                tag = '"' + hashlib.sha256(pixels).hexdigest() + '"'
                if self.headers.get('If-None-Match') == tag:
                    return self.reply(304, tag=tag)
                return self.reply(200, pixels, tag)
            payload = normalize(read(self.server.snapshot), datetime.now(JST), publishing=False)
        except (OSError, ValueError, KeyError, TypeError, RecursionError, OverflowError):
            return self.reply(503)
        self.reply(200, payload)

    def send_error(self, code, *args, **kwargs):
        self.reply(code)


class Service(HTTPServer):
    def __init__(self, address, snapshot, token, cert, key, writer=None):
        check(re.fullmatch(rb'[A-Za-z0-9_-]{32,128}', token))
        self.auth = b'Bearer ' + token
        self.writer = None
        if writer is not None:
            check(re.fullmatch(rb'[A-Za-z0-9_-]{32,128}', writer) and writer != token)
            self.writer = b'Bearer ' + writer
        self.snapshot = snapshot
        self.context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        self.context.minimum_version = ssl.TLSVersion.TLSv1_2
        self.context.load_cert_chain(cert, key)
        super().__init__(address, Handler)

    def get_request(self):
        sock, address = super().get_request()
        sock.settimeout(6)
        try:
            return self.context.wrap_socket(sock, server_side=True), address
        except OSError:
            sock.close()
            raise

    def handle_error(self, request, client_address):
        # Never log client addresses, headers or request bodies.
        print('Request failed', file=sys.stderr)


def main():
    os.umask(0o077)
    command, = sys.argv[1:]
    if command in ('init-token', 'init-writer'):
        setting = 'HABITS_TOKEN_FILE' if command == 'init-token' else 'HABITS_WRITER_FILE'
        with Path(os.environ[setting]).open('x') as f:
            f.write(secrets.token_urlsafe(32))
        return
    snapshot = Path(os.environ['HABITS_STATE_DIR']) / 'today.json'
    if command == 'publish':
        publish(snapshot, sys.stdin.buffer.read(LIMIT+1), datetime.now(JST))
    elif command == 'serve':
        address = (os.environ['HABITS_BIND'], int(os.environ.get('HABITS_PORT', 8443)))
        check(address[0] not in ('', '0.0.0.0'))
        token = read(Path(os.environ['HABITS_TOKEN_FILE'])).strip()
        writer_path = os.environ.get('HABITS_WRITER_FILE')
        writer = read(Path(writer_path)).strip() if writer_path else None
        with Service(address, snapshot, token, os.environ['HABITS_CERT_FILE'],
                     os.environ['HABITS_KEY_FILE'], writer) as server:
            server.serve_forever()
    else:
        raise ValueError


if __name__ == '__main__':
    try:
        main()
    except (OSError, ValueError, KeyError, TypeError, RecursionError, OverflowError):
        sys.exit('Check habits input, state directory, and service configuration.')
