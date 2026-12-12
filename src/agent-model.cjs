// Run in the bundled Harness host only. The native account client owns the
// authenticated connection. No provider key or account cookie enters a tool.
const net = require('node:net');
const crypto = require('node:crypto');
const { Readable } = require('node:stream');
const path = require('node:path');
const { DatabaseSync } = require('node:sqlite');
const nativePipe = process.env.FBW_AGENT_PIPE;
delete process.env.FBW_AGENT_PIPE;
const originalFetch = globalThis.fetch;
let pendingRequests;
function requestNumber(key) {
  if (!pendingRequests) {
    const connection = new DatabaseSync(path.join(process.env.DSH_HOME, 'pending-model-requests.sqlite'));
    try {
      connection.exec('PRAGMA busy_timeout=5000; CREATE TABLE IF NOT EXISTS pending (fingerprint TEXT PRIMARY KEY, id TEXT NOT NULL, updated INTEGER NOT NULL)');
    } catch (error) { connection.close(); throw error; }
    pendingRequests = connection;
  }
  const now = Date.now();
  pendingRequests.exec('BEGIN IMMEDIATE');
  try {
    pendingRequests.prepare('DELETE FROM pending WHERE updated < ?').run(now - 10 * 60_000);
    const {id} = pendingRequests.prepare('INSERT INTO pending VALUES(?,?,?) ON CONFLICT(fingerprint) DO UPDATE SET updated=excluded.updated RETURNING id')
      .get(key,crypto.randomUUID(),now);
    pendingRequests.exec('COMMIT');
    return id;
  } catch (error) { pendingRequests.exec('ROLLBACK'); throw error; }
}

async function modelFetch(input, init) {
  const request = new Request(input, init);
  const body = Buffer.from(await request.arrayBuffer());
  if (request.method !== 'POST' || body.length > 5 * 1024 * 1024)
    return new Response('Invalid model request', {status: 400});
  const key = crypto.createHash('sha256').update(body).digest('hex');
  const id = requestNumber(key);
  const socket = net.createConnection(nativePipe);
  const abort = () => socket.destroy(new Error('Model request cancelled'));
  request.signal.addEventListener('abort', abort, {once: true});
  socket.once('close', () => request.signal.removeEventListener('abort', abort));
  const header = Buffer.from(JSON.stringify({id, size: body.length}) + '\n');
  socket.once('connect', () => socket.write(Buffer.concat([header, body])));
  const stream = socket[Symbol.asyncIterator]();
  try {
    if (request.signal.aborted) abort();
    let prefix = Buffer.alloc(0);
    while (!prefix.includes(10)) {
      const part = await stream.next();
      if (part.done || prefix.length > 128) throw new Error('Agent transport returned no HTTP status');
      prefix = Buffer.concat([prefix, part.value]);
    }
    const split = prefix.indexOf(10);
    const status = Number(prefix.subarray(0, split).toString());
    if (!Number.isInteger(status) || status < 200 || status > 599) throw new Error('Invalid model status');
    async function* chunks() {
      let pendingLine = '', overlong = false, eventName = '', data = '', completed = false;
      try {
        const inspect = part => {
          if (status !== 200 || completed) return;
          // The event header precedes its payload. Only a dispatched SSE event
          // with a matching payload acknowledges the request.
          const lines = part.toString('latin1').split('\n');
          for (let i = 0; i < lines.length; i++) {
            const text = lines[i];
            if (pendingLine.length + text.length > 4096) overlong = true;
            if (!overlong) pendingLine += text;
            if (i === lines.length - 1) break;
            const line = pendingLine.replace(/\r$/, '');
            if (overlong) data = null;
            else if (line === '') {
              if (data && (!eventName || eventName === 'message_stop')) {
                try { completed = JSON.parse(data).type === 'message_stop'; } catch {}
              }
              if (completed) return;
              data = ''; eventName = '';
            } else if (line.startsWith('event:')) eventName = line.slice(6).trim();
            else if (line.startsWith('data:') && data !== null) {
              const value = line.slice(5).replace(/^ /, '');
              data = data.length + value.length < 4096 ? data + value + '\n' : null;
            }
            pendingLine = ''; overlong = false;
          }
        };
        if (prefix.length > split + 1) {
          const first = prefix.subarray(split + 1);
          inspect(first); yield first;
        }
        for await (const part of stream) { inspect(part); yield part; }
        if (status === 200 && !completed) throw new Error('Claude 回执中断，本次请求将沿原编号核对。');
        if (completed || status === 400 || status === 422)
          pendingRequests.prepare('DELETE FROM pending WHERE fingerprint=? AND id=?').run(key,id);
      } finally { socket.destroy(); }
    }
    return new Response(Readable.toWeb(Readable.from(chunks())), {status,
      headers: {'content-type': status === 200 ? 'text/event-stream' : 'application/json'}});
  } catch (error) { socket.destroy(); throw error; }
}
globalThis.fetch = (input, init) => {
  const url = new URL(typeof input === 'string' ? input : input.url || input.toString());
  if (url.origin !== 'https://fbwx-agent.invalid') return originalFetch(input, init);
  if (url.pathname !== '/v1/messages') return Promise.resolve(new Response('Unknown route', {status: 404}));
  return modelFetch(input, init);
};
