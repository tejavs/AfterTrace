// Developer tool: decodes every .ogg in the given folders to 44.1 kHz 16-bit mono WAV, using the decoder in
// Microsoft Edge (headless, talking only to this script on 127.0.0.1). Nothing to install.
// Usage: node tools/audio/ogg2wav.mjs <output folder> <input folders...>      See make_sounds.py.
import http from 'node:http';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { spawn } from 'node:child_process';

const [outDir, ...inDirs] = process.argv.slice(2);
if (!outDir || !inDirs.length) { console.error('usage: ogg2wav.mjs <out> <in...>'); process.exit(2); }
fs.mkdirSync(outDir, { recursive: true });
const files = inDirs.flatMap(d => fs.readdirSync(d).filter(f => f.endsWith('.ogg')).map(f => path.join(d, f)));

const page = `<script>(async () => {
  const n = ${files.length};
  for (let i = 0; i < n; ++i) {
    let body = new ArrayBuffer(0);
    try {
      const ogg = await (await fetch('/in/' + i)).arrayBuffer();
      const a = await new OfflineAudioContext(1, 1, 44100).decodeAudioData(ogg);
      const pcm = new Int16Array(a.length);
      for (let c = 0; c < a.numberOfChannels; ++c) {
        const d = a.getChannelData(c);
        for (let k = 0; k < a.length; ++k)
          pcm[k] = Math.max(-32768, Math.min(32767, pcm[k] + d[k] / a.numberOfChannels * 32767));
      }
      body = pcm.buffer;
    } catch (e) {}
    await fetch('/out/' + i, { method: 'POST', body });
  }
  await fetch('/done', { method: 'POST' });
})()</script>`;

let ok = 0, edge;
const server = http.createServer((req, res) => {
  const m = req.url.match(/^\/(in|out)\/(\d+)$/);
  if (m && m[1] === 'in') return res.end(fs.readFileSync(files[+m[2]]));
  const chunks = [];
  req.on('data', c => chunks.push(c)).on('end', () => {
    if (m) {
      const pcm = Buffer.concat(chunks), h = Buffer.alloc(44);
      h.write('RIFF', 0); h.writeUInt32LE(36 + pcm.length, 4); h.write('WAVEfmt ', 8); h.writeUInt32LE(16, 16);
      h.writeUInt16LE(1, 20); h.writeUInt16LE(1, 22); h.writeUInt32LE(44100, 24); h.writeUInt32LE(88200, 28);
      h.writeUInt16LE(2, 32); h.writeUInt16LE(16, 34); h.write('data', 36); h.writeUInt32LE(pcm.length, 40);
      if (pcm.length) { fs.writeFileSync(path.join(outDir, path.basename(files[+m[2]], '.ogg') + '.wav'), Buffer.concat([h, pcm])); ++ok; }
      else console.log('failed:', files[+m[2]]);
      return res.end();
    }
    if (req.url === '/done') { res.end(); console.log(`${ok} of ${files.length} converted`); edge.kill(); server.close(); server.closeAllConnections(); return; }
    res.setHeader('content-type', 'text/html');
    res.end(page);
  });
});
server.listen(0, '127.0.0.1', () => {
  const exe = ['C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe', 'C:/Program Files/Microsoft/Edge/Application/msedge.exe'].find(fs.existsSync);
  const profile = fs.mkdtempSync(path.join(os.tmpdir(), 'ogg2wav-'));
  edge = spawn(exe, ['--headless=new', '--no-first-run', `--user-data-dir=${profile}`, `http://127.0.0.1:${server.address().port}/`], { stdio: 'ignore' });
});
setTimeout(() => { console.error('timed out'); edge?.kill(); process.exit(1); }, 120000).unref();
