// Invoked by the native project importer with a single selected, local transcript on stdin.
const { createZstdDecompress } = require('node:zlib');
const { createInterface } = require('node:readline');
const { Transform } = require('node:stream');
const { pipeline } = require('node:stream/promises');
const path = require('node:path');

function publicText(text) {
  return text.replace(/-----BEGIN [^-]*PRIVATE KEY-----[\s\S]*?-----END [^-]*PRIVATE KEY-----/gi, '[已隐藏密钥]')
    .replace(/\b(?:sk[-_][\w-]{10,}|gh[pousr]_[\w-]{12,}|github_pat_[\w-]{12,}|AKIA[A-Z0-9]{16}|eyJ[\w-]{6,}\.[\w-]+\.[\w-]+)/g, '[已隐藏凭据]')
    .replace(/(?:Bearer|Basic) +[\w+/.~=-]{6,}/gi, '[已隐藏授权]')
    .replace(/((?:password|passwd|secret|[a-z_]*(?:api[_-]?key|token)|密码|密钥|令牌)["']?\s*[:=：]\s*)(?:"[^"]*"|'[^']*'|[^\s,;&}]+)/gi, '$1[已隐藏]');
}

async function readTranscript() {
  const [id, cwd] = process.argv.slice(1);
  const limiter = new Transform({transform(chunk, enc, callback) {
    expanded += chunk.length;
    callback(expanded > 192 * 1024 * 1024 ? Error('too large') : null, chunk);
  }});
  let expanded = 0, lineCount = 0, open = false, completed = false, textBytes = 0;
  const sections = [];
  let turn = [];
  const stream = pipeline(process.stdin, createZstdDecompress(), limiter);
  // Observe decompressor failure immediately, even while awaiting the next line.
  stream.catch(() => {});
  for await (const line of createInterface({input: limiter, crlfDelay: Infinity})) {
    if (!line) continue;
    const e = JSON.parse(line);
    if (++lineCount === 1) {
      if (e.type !== 'session' || e.version !== 4 || e.id !== id || e.isSeeded || e.delegationDepth !== 0 ||
          typeof e.cwd !== 'string' || path.win32.normalize(e.cwd).toLowerCase() !== path.win32.normalize(cwd).toLowerCase()) throw Error('scope');
      continue;
    }
    if (e.type === 'turn/start') { open = true; completed = false; turn = []; continue; }
    if (e.type === 'turn/end') {
      completed = open && e.data?.reason?.kind === 'completed';
      if (completed) sections.push(...turn);
      open = false; turn = []; continue;
    }
    if (!open || e.surfaceOp !== 'append') continue;
    const message = e.type === 'user/message' ? e.data : e.type === 'assistant/message' ? e.data?.message : null;
    const user = e.type === 'user/message' && message?.role === 'user' && message.source?.kind === 'user';
    const assistant = e.type === 'assistant/message' && message?.role === 'assistant' && message.source?.kind === 'model';
    if ((!user && !assistant) || !Array.isArray(message.content)) continue;
    const text = message.content.filter(p => p?.type === 'text' && typeof p.text === 'string')
      .map(p => publicText(p.text)).join('\n').trim();
    if (!text) continue;
    textBytes += Buffer.byteLength(text);
    if (textBytes > 8 * 1024 * 1024) throw Error('too large');
    turn.push((user ? '## 用户' : '## 助手') + '\n\n' + text);
  }
  await stream;
  if (!completed || open || !sections.length) throw Error('unavailable');
  process.stdout.write('# 历史对话\n\n' + sections.join('\n\n') + '\n');
}
readTranscript().catch(() => { process.exit(1); });
