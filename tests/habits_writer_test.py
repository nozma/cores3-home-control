import http.client
from http.server import HTTPServer
from pathlib import Path
import sys
import threading
import unittest
import uuid

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'nas'))
from habits_writer import Writer, ROUTE


class TestWriter(unittest.TestCase):
    def test_restrictions(self):
        records = []
        with HTTPServer(('127.0.0.1', 0), Writer) as server:
            server.login = b'fixture'
            server.seen = {}
            server.publish = lambda route, mime, data: records.append(data) or 200
            thread = threading.Thread(target=server.serve_forever, daemon=True)
            thread.start()
            try:
                headers = {'Content-Type': 'application/json',
                           'X-CoreS3-Execute': 'yes',
                           'Idempotency-Key': str(uuid.uuid4()),
                           'Tailscale-User-Login': 'fixture'}

                def post(path=ROUTE, data=b'{}', **changes):
                    conn = http.client.HTTPConnection(*server.server_address, timeout=3)
                    try:
                        conn.request('POST', path, data, dict(headers, **changes))
                        return conn.getresponse().status
                    finally:
                        conn.close()

                self.assertEqual(post('/other'), 404)
                self.assertEqual(post(**{'Tailscale-User-Login': 'unknown'}), 403)
                self.assertEqual(post(**{'Idempotency-Key': 'invalid'}), 400)
                self.assertEqual(post(**{'X-CoreS3-Execute': 'no'}), 400)
                self.assertEqual(post(data=b'x'*4097), 413)
                self.assertEqual(records, [])
                self.assertEqual(post(), 200)
                self.assertEqual(post(), 409)
                self.assertEqual(records, [b'{}'])
                image = bytes(43200)
                headers.update({'Content-Type': 'application/octet-stream', 'Idempotency-Key': str(uuid.uuid4())})
                self.assertEqual(post('/habits/v1/avatar', image[:-1]), 413)
                self.assertEqual(post('/habits/v1/avatar', image), 200)
                self.assertEqual(records[-1], image)
            finally:
                server.shutdown()
                thread.join()


if __name__ == '__main__':
    unittest.main()
