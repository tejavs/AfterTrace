// Serves build-web/site for testing, gzip-compressed like a real web host. Usage: node tools/serve_web.mjs [port]
import http from 'node:http'; import fs from 'node:fs'; import path from 'node:path'; import zlib from 'node:zlib'; import { fileURLToPath } from 'node:url';
const root = path.join(path.dirname(fileURLToPath(import.meta.url)), '..', 'build-web', 'site');
const types = { '.html': 'text/html', '.js': 'text/javascript', '.wasm': 'application/wasm' };
const cache = new Map();
http.createServer((q, r) => {
  const f = path.join(root, path.normalize(decodeURIComponent(q.url.split('?')[0])).replace(/[\\/]$/, '/index.html'));
  if (!f.startsWith(root) || !fs.existsSync(f)) { r.writeHead(404); return r.end(); }
  const key = f + fs.statSync(f).mtimeMs;
  if (!cache.has(key)) cache.set(key, zlib.gzipSync(fs.readFileSync(f), { level: 6 }));
  r.writeHead(200, { 'content-type': types[path.extname(f)] ?? 'application/octet-stream', 'content-encoding': 'gzip', 'cache-control': 'no-store' });
  r.end(cache.get(key));
}).listen(+(process.argv[2] ?? 8090), '127.0.0.1');
