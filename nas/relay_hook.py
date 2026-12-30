"""Insert the exact, write-only route after the relay's identity and origin checks."""
def forward_habits(handler):
    import http.client
    import re
    if handler.path not in ('/habits/v1/publish', '/habits/v1/avatar'):
        return handler.error(404, 'unknown_route')
    avatar = handler.path == '/habits/v1/avatar'
    mime = 'application/octet-stream' if avatar else 'application/json'
    if handler.headers.get_all('X-CoreS3-Execute') != ['yes']:
        return handler.error(400, 'execute_required')
    ids = handler.headers.get_all('Idempotency-Key', [])
    if len(ids) != 1 or not re.fullmatch('[a-fA-F0-9-]{36}', ids[0]):
        return handler.error(400, 'invalid_idempotency_key')
    lengths = handler.headers.get_all('Content-Length', [])
    if 'Transfer-Encoding' in handler.headers or len(lengths) != 1 or not re.fullmatch('[0-9]{1,5}', lengths[0]):
        return handler.error(411, 'invalid_length')
    size = int(lengths[0])
    if not (size == 43200 if avatar else 0 < size <= 4096):
        return handler.error(413, 'invalid_length')
    if handler.headers.get_content_type() != mime:
        return handler.error(415, 'invalid_media_type')
    conn = http.client.HTTPConnection('127.0.0.1', 18084, timeout=8)
    try:
        body = handler.rfile.read(size)
        if len(body) != size:
            return handler.error(400, 'incomplete_body')
        conn.request('POST', handler.path, body, {
            'Content-Type': mime,
            'Tailscale-User-Login': handler.headers['Tailscale-User-Login'],
            'Idempotency-Key': ids[0],
            'X-CoreS3-Execute': 'yes',
        })
        status = conn.getresponse().status
    except (OSError, http.client.HTTPException):
        status = 502
    finally:
        conn.close()
    if status != 200:
        return handler.error(status, 'publish_failed')
    return handler.reply(200, {'published': True})
