from datetime import datetime, timedelta
import http.client
import json
from pathlib import Path
import secrets
import ssl
import subprocess
import sys
import tempfile
import threading
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'nas'))
import habits


def sample(now):
    return dict(date=now.date().isoformat(),
                habits=[dict(key=k, state='pending', detail='練習') for k in reversed(habits.KEYS)],
                next=None, ignored='omit')


class TestHabits(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.path = self.root / 'today.json'
        self.now = datetime(2030, 2, 3, 10, tzinfo=habits.JST)

    def test_atomic(self):
        data = sample(self.now)
        habits.publish(self.path, json.dumps(data).encode(), self.now)
        initial = self.path.read_bytes()
        doc = json.loads(initial)
        self.assertNotIn('ignored', doc)
        self.assertEqual([r['key'] for r in doc['habits']], list(habits.KEYS))
        self.assertIsNone(doc['next'])
        for key, value in [('updated_at', (self.now-timedelta(minutes=1)).isoformat()),
                           ('date', '2030-02-02'), ('habits', [data['habits'][0]]*3),
                           ('next', dict(time='24:00', label='練習'))]:
            with self.assertRaises(ValueError):
                habits.publish(self.path, json.dumps(dict(data, **{key:value})).encode(), self.now)
            self.assertEqual(initial, self.path.read_bytes())
        for bad in (b'', b'{}'*3000, b'{"date":"a","date":"b"}'):
            with self.assertRaises(ValueError):
                habits.publish(self.path, bad, self.now)
        with self.assertRaises(ValueError):
            habits.normalize(initial, self.now+timedelta(days=1), publishing=False)

    def test_readonly(self):
        self.https(False)

    def test_writer(self):
        self.https(True)

    def https(self, enabled):
        key, cert = self.root/'key', self.root/'cert'
        subprocess.run(['openssl','req','-x509','-newkey','rsa:2048','-nodes','-days','1',
                        '-subj','/CN=localhost','-addext','subjectAltName=DNS:localhost',
                        '-keyout',key,'-out',cert], check=True, capture_output=True)
        token = secrets.token_urlsafe(32)
        writer = secrets.token_urlsafe(32)
        context = ssl.create_default_context(cafile=str(cert))
        with self.assertRaises(ValueError):
            habits.Service(('localhost',0), self.path, token.encode(), cert, key, token.encode())
        with habits.Service(('localhost',0), self.path, token.encode(), cert, key,
                            writer.encode() if enabled else None) as server:
            thread = threading.Thread(target=server.serve_forever,daemon=True)
            thread.start()
            def get(method='GET', path=habits.ROUTE, auth=True, credential=token, body=None, tag=None):
                conn = http.client.HTTPSConnection('localhost',server.server_port,context=context,timeout=4)
                try:
                    headers = {'Authorization':'Bearer '+credential} if auth else {}
                    headers['Content-Type'] = 'application/octet-stream' if path == habits.AVATAR else 'application/json'
                    if tag:
                        headers['If-None-Match'] = tag
                    conn.request(method, path, body=body, headers=headers)
                    res = conn.getresponse()
                    value = res.read()
                    self.assertEqual(int(res.getheader('Content-Length',0)),len(value))
                    return res.status, value
                finally:
                    conn.close()
            try:
                self.assertEqual(get(auth=False),(401,b''))
                self.assertEqual(get(path='/other'),(404,b''))
                self.assertEqual(get(method='POST'),(404,b''))
                self.assertEqual(get(),(503,b''))
                now = datetime.now(habits.JST)
                def post(body, credential=writer):
                    return get('POST', habits.PUBLISH, True, credential, body)
                payload = json.dumps(sample(now)).encode()
                self.assertEqual(get(credential=writer), (401,b''))
                self.assertEqual(post(payload,token), (401 if enabled else 404,b''))
                self.assertEqual(post(payload), (200 if enabled else 404,b''))
                image = b'rgb' * (120 * 120)
                def upload(data):
                    return get('POST', habits.AVATAR, True, writer, data)[0]
                self.assertEqual(get(path=habits.AVATAR,auth=False)[0],401)
                self.assertEqual(upload(image),200 if enabled else 404)
                if enabled:
                    self.assertEqual(upload(image[:-1]),413)
                    self.assertEqual(get(path=habits.AVATAR),(200,image))
                    tag = '"' + habits.hashlib.sha256(image).hexdigest() + '"'
                    self.assertEqual(get(path=habits.AVATAR,tag=tag),(304,b''))
                    self.assertEqual(upload(image[::-1]),200)
                    self.assertEqual(get(path=habits.AVATAR,tag=tag),(200,image[::-1]))
                    original = self.path.read_bytes()
                    self.assertEqual(post(b'{}'),(400,b''))
                    self.assertEqual(post(b' '*4097),(413,b''))
                    self.assertEqual(self.path.read_bytes(), original)
                else:
                    self.assertFalse(self.path.exists())
                    habits.publish(self.path,payload,now)
                self.assertEqual(get(),(200,self.path.read_bytes()))
                self.path.write_bytes(b'{')
                self.assertEqual(get(),(503,b''))
            finally:
                server.shutdown()
                thread.join()


if __name__ == '__main__':
    unittest.main()
