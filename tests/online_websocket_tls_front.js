// A TLS front on loopback for online_websocket_tls_tests: answers GET /health and completes a WebSocket upgrade with
// the given certificate. It speaks nothing else; the lobby protocol is tested elsewhere.
// Usage: node online_websocket_tls_front.js <cert.pem> <key.pem>   (prints "port=<n>" once listening; exits on stdin end)
'use strict';
const crypto = require('node:crypto');
const fs = require('node:fs');
const tls = require('node:tls');

const [certFile, keyFile] = process.argv.slice(2);
if (!certFile || !keyFile) {
  process.stderr.write('usage: node online_websocket_tls_front.js <cert.pem> <key.pem>\n');
  process.exit(2);
}

const WS_GUID = '258EAFA5-E914-47DA-95CA-C5AB0DC85B11';

function answer(socket, head) {
  const lines = head.split('\r\n');
  const [method, path] = lines[0].split(' ');
  const headers = {};
  for (const line of lines.slice(1)) {
    const colon = line.indexOf(':');
    if (colon > 0) headers[line.slice(0, colon).trim().toLowerCase()] = line.slice(colon + 1).trim();
  }
  const key = headers['sec-websocket-key'];
  if (method === 'GET' && key && (headers.upgrade || '').toLowerCase() === 'websocket') {
    const accept = crypto.createHash('sha1').update(key + WS_GUID).digest('base64');
    socket.write('HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n' +
      `Sec-WebSocket-Accept: ${accept}\r\n\r\n`);
    return;
  }
  const ok = method === 'GET' && path === '/health';
  const body = ok ? '{"status":"ok"}' : '{"error":"not_found"}';
  socket.end(`HTTP/1.1 ${ok ? '200 OK' : '404 Not Found'}\r\nContent-Type: application/json\r\n` +
    `Content-Length: ${Buffer.byteLength(body)}\r\nConnection: close\r\n\r\n${body}`);
}

const server = tls.createServer({ cert: fs.readFileSync(certFile), key: fs.readFileSync(keyFile) }, (socket) => {
  let buffered = '';
  socket.setTimeout(10000, () => socket.destroy());
  socket.on('error', () => {});
  socket.on('data', (chunk) => {
    if (buffered === null) return;
    buffered += chunk.toString('latin1');
    if (buffered.length > 16384) return socket.destroy();
    const end = buffered.indexOf('\r\n\r\n');
    if (end < 0) return;
    const head = buffered.slice(0, end);
    buffered = null;
    answer(socket, head);
  });
});
server.on('tlsClientError', () => {});
server.listen(0, '127.0.0.1', () => {
  process.stdout.write(`port=${server.address().port}\n`);
});
process.stdin.resume();
process.stdin.on('end', () => process.exit(0));
