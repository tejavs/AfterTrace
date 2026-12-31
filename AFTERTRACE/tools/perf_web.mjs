// Measures the browser build in Microsoft Edge (own window, frame limit off) while a 7-bot match runs.
// Usage: node tools/perf_web.mjs   (starts its own server; needs build-web/site)
import { spawn } from 'node:child_process'; import fs from 'node:fs'; import os from 'node:os'; import path from 'node:path';
const server = spawn('node', ['tools/serve_web.mjs', '8091'], { stdio: 'ignore' });
const exe = ['C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe', 'C:/Program Files/Microsoft/Edge/Application/msedge.exe'].find(fs.existsSync);
const sleep = ms => new Promise(r => setTimeout(r, ms));
// Times the graphics work of every frame on the graphics chip itself.
const gpuTimer = `(() => { const raf = window.requestAnimationFrame.bind(window); let g, x; const open = []; window.gpuMs = [];
  window.requestAnimationFrame = cb => raf(t => { const c = document.getElementById('canvas');
    if (!g && window.gameStats && c) { g = c.getContext('webgl2'); x = g && g.getExtension('EXT_disjoint_timer_query_webgl2'); }
    if (!x || open.length > 8) { while (x && open.length && g.getQueryParameter(open[0], g.QUERY_RESULT_AVAILABLE)) { gpuMs.push(g.getQueryParameter(open[0], g.QUERY_RESULT) / 1e6); g.deleteQuery(open.shift()); } return cb(t); }
    const q = g.createQuery(); g.beginQuery(x.TIME_ELAPSED_EXT, q); cb(t); g.endQuery(x.TIME_ELAPSED_EXT); open.push(q);
    while (open.length > 1 && g.getQueryParameter(open[0], g.QUERY_RESULT_AVAILABLE)) { gpuMs.push(g.getQueryParameter(open[0], g.QUERY_RESULT) / 1e6); g.deleteQuery(open.shift()); }
    if (gpuMs.length > 4000) gpuMs.splice(0, 2000); }); })()`;
async function run(name, { low = false, cpu = 1, w = 1366, h = 768, query = '' }) {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'atperf-'));
  const edge = spawn(exe, ['--headless=new', '--remote-debugging-port=0', `--user-data-dir=${dir}`, '--no-first-run', '--mute-audio',
    '--disable-gpu-vsync', '--disable-frame-rate-limit', `--window-size=${w},${h}`, ...(low ? ['--force_low_power_gpu'] : ['--force_high_performance_gpu']), 'about:blank'], { stdio: 'ignore' });
  try {
    const pf = path.join(dir, 'DevToolsActivePort');
    for (let i = 0; i < 100 && !fs.existsSync(pf); ++i) await sleep(100);
    await sleep(200);
    const port = fs.readFileSync(pf, 'utf8').split('\n')[0];
    const page = (await (await fetch(`http://127.0.0.1:${port}/json`)).json()).find(t => t.type === 'page');
    const ws = new WebSocket(page.webSocketDebuggerUrl); await new Promise(r => ws.onopen = r);
    let id = 0; const wait = new Map();
    ws.onmessage = m => { const d = JSON.parse(m.data); wait.get(d.id)?.(d.result); };
    const send = (method, params = {}) => new Promise(r => { wait.set(++id, r); ws.send(JSON.stringify({ id, method, params })); });
    const js = async e => (await send('Runtime.evaluate', { expression: e, returnByValue: true, awaitPromise: true })).result.value;
    await send('Emulation.setDeviceMetricsOverride', { width: w, height: h, deviceScaleFactor: 1, mobile: false });
    await send('Page.enable'); await send('Page.addScriptToEvaluateOnNewDocument', { source: gpuTimer });
    if (cpu > 1) await send('Emulation.setCPUThrottlingRate', { rate: cpu });
    await send('Page.navigate', { url: `http://127.0.0.1:8091/?auto&bots=7&skill=2&mute${query}` });
    for (let i = 0; i < 300 && !(await js('!!(window.gameStats && gameStats.inMatch)')); ++i) await sleep(100);
    await sleep(5000);
    const s = [];
    for (let i = 0; i < 4; ++i) { await sleep(1000); s.push(await js('gameStats')); }
    const avg = k => s.reduce((a, x) => a + x[k], 0) / s.length;
    const g = await js('(()=>{const a=gpuMs.slice().sort((x,y)=>x-y);return a.length?[a[a.length>>1],a[Math.floor(a.length*.95)]]:[0,0]})()');
    const gpu = await js(`(()=>{const g=document.getElementById('canvas').getContext('webgl2');return g.getParameter(g.getExtension('WEBGL_debug_renderer_info').UNMASKED_RENDERER_WEBGL)})()`);
    console.log(`${name.padEnd(34)} ${avg('fps').toFixed(0).padStart(4)} fps  worst frame ${Math.max(...s.map(x => x.longestFrame)).toFixed(0).padStart(3)} ms  game code ${avg('cpuAvg').toFixed(1)} ms  graphics ${g[0].toFixed(2)} ms (busy ${g[1].toFixed(2)})  load ${(await js('gameLoadMs') / 1000).toFixed(1)} s  mem ${s[0].memoryMB} MB  ${s[0].width}x${s[0].height}  ${gpu.replace(/ANGLE \((.*?),.*? (.*?) \(0x.*/, '$2').slice(0, 60)}`);
    ws.close();
  } finally { edge.kill(); await sleep(500); try { fs.rmSync(dir, { recursive: true, force: true }); } catch {} }
}
await sleep(300);
await run('laptop size', {});
await run('laptop size, 60% detail', { query: '&scale=0.6' });
await run('small web frame', { w: 907, h: 510 });
await run('laptop size, processor 6x slower', { cpu: 6 });
server.kill(); process.exit(0);
