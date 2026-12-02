// A local HTTP server for manual testing (npm run local). It uses node:sqlite and an in-memory store; nothing here is
// deployed. Set CRACKDOWN_BUG_REPORT_ADMIN_TOKEN to a long random value to enable /admin locally.
import { createServer } from 'node:http';

import { handleAdmin, isAdminPath } from '../src/admin.js';
import { handlePublic } from '../src/api.js';
import { localService } from './host.js';

const PORT = Number(process.env.PORT ?? 8787);
const { service } = localService({ log: (text) => console.log(text) });
const env = { CRACKDOWN_BUG_REPORT_ADMIN_TOKEN: process.env.CRACKDOWN_BUG_REPORT_ADMIN_TOKEN ?? '' };
const desk = {
  submit: async (...a) => service.submit(...a),
  statuses: async (...a) => service.statuses(...a),
  read: async (...a) => service.read(...a),
  feedback: async (...a) => service.feedback(...a),
  dumpStart: async (...a) => service.dumpStart(...a),
  dumpChunk: async (...a) => service.dumpChunk(...a),
  dumpEnd: async (...a) => service.dumpEnd(...a),
  dumpContent: async (ticket) => service.dumpContent(ticket),
  list: async () => service.list(),
  get: async (ticket) => service.get(ticket),
  setStatus: async (ticket, change) => service.setStatus(ticket, change),
  remove: async (ticket) => service.remove(ticket),
};

// Node's fetch Request needs an absolute URL; wrap the incoming request.
const toRequest = (req) => new Request(`http://localhost:${PORT}${req.url}`, {
  method: req.method,
  headers: req.headers,
  body: req.method === 'GET' || req.method === 'HEAD' ? undefined : req,
  duplex: 'half',
});

const server = createServer(async (req, res) => {
  const request = toRequest(req);
  const pathname = new URL(request.url).pathname;
  const response = isAdminPath(pathname)
    ? await handleAdmin(request, env, desk)
    : await handlePublic(request, env, desk).catch(() => new Response('{"error":"unavailable"}', { status: 502 }));
  res.writeHead(response.status, Object.fromEntries(response.headers));
  res.end(Buffer.from(await response.arrayBuffer()));
});

server.listen(PORT, () => console.log(`crackdown-bug-reports local server on http://localhost:${PORT}`));