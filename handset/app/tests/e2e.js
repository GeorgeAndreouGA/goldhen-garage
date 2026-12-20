// Handset phone-app test: drives the real pages (the live phone page served by the host build of Handset, and the app's shelf)
// in Chromium with a pretend app bridge standing in for Android/iOS. What it cannot show: the real WebView, the real storage,
// the real scan of the Wi-Fi. Those are native code, see app/android and app/ios.
// Usage: node e2e.js <repo-root> <fake-console-root> <shots-dir>
const { chromium, devices } = require('playwright');
const http = require('http'), net = require('net'), fs = require('fs'), path = require('path'), cp = require('child_process');

const [repo, fake, shots] = process.argv.slice(2);
fs.mkdirSync(shots, { recursive: true });
const www = path.join(repo, 'handset/app/build/assets/www');
const bin = path.join(repo, 'handset/source/bin/handset-host');
const PORT = 7410;
let failed = 0;
const ok = (c, m) => { console.log((c ? 'ok   ' : 'FAIL ') + m); if (!c) failed++; };
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

let host = null, key = '';
function startHost() {
  return new Promise((res, rej) => {
    host = cp.spawn(bin, [], { cwd: path.join(repo, 'handset/source'), env: { ...process.env, HANDSET_ROOT: fake, HANDSET_FAKE_NET: '192.168.1.24/255.255.255.0' } });
    let buf = '';
    host.stdout.on('data', (d) => { buf += d; const m = /#(\d{6})/.exec(buf); if (m && !key) { key = m[1]; res(); } });
    host.on('error', rej);
    setTimeout(() => rej(new Error('host did not start')), 8000);
  });
}
function stopHost() { return new Promise((r) => { if (!host) return r(); host.once('exit', () => { host = null; r(); }); host.kill(); }); }
function probe(ip, port) {
  return new Promise((res) => {
    const rq = http.get({ host: ip, port, path: '/ping', timeout: 1500 }, (r) => { let b = ''; r.on('data', (d) => (b += d)); r.on('end', () => { try { res(JSON.parse(b)); } catch (e) { res(null); } }); });
    rq.on('error', () => res(null)); rq.on('timeout', () => { rq.destroy(); res(null); });
  });
}
const mime = { '.html': 'text/html', '.js': 'text/javascript', '.css': 'text/css', '.woff2': 'font/woff2', '.png': 'image/png' };
const site = http.createServer((q, s) => {
  const f = path.join(www, q.url.split('?')[0].split('#')[0] === '/' ? 'shelf.html' : q.url.split('?')[0]);
  if (!f.startsWith(www) || !fs.existsSync(f)) { s.writeHead(404); return s.end(); }
  s.writeHead(200, { 'Content-Type': mime[path.extname(f)] || 'application/octet-stream' }); s.end(fs.readFileSync(f));
});

(async () => {
  await startHost();
  await new Promise((r) => site.listen(8099, '127.0.0.1', r));
  const browser = await chromium.launch();
  const ctx = await browser.newContext({ ...devices['iPhone 13'], deviceScaleFactor: 2 });
  const page = await ctx.newPage();
  const errors = [];
  page.on('pageerror', (e) => errors.push(e.message));
  page.on('console', (m) => { if (m.type() === 'error') errors.push(m.text()); });

  // ---- the pretend app: a bridge in the page, answered here, with files kept in memory like the real app keeps them on disk
  const store = new Map(); let cons = null; const log = [];
  await ctx.exposeFunction('__nodeCall', async (method, args) => {
    log.push(method);
    switch (method) {
      case 'app.info': return { platform: 'android', version: '1.05' };
      case 'store.get': return store.has(args.name) ? store.get(args.name) : null;
      case 'store.put': case 'store.putBin': store.set(args.name, method === 'store.put' ? args.text : args.b64); return true;
      case 'store.getBin': return store.has(args.name) ? store.get(args.name) : null;
      case 'console.get': return cons;
      case 'console.set': cons = { ip: args.ip, port: args.port }; return true;
      case 'console.probe': if (args.ip === '10.9.9.9') { await sleep(1500); return null; } return probe(args.ip, args.port);   // 10.9.9.9 is a PS4 that never answers, slowly
      case 'console.find': { const r = await probe('127.0.0.1', PORT); return r ? [{ ip: '127.0.0.1', port: PORT, version: r.version }] : []; }
      case 'nav.shelf': setTimeout(() => page.goto('http://127.0.0.1:8099/shelf.html#stay'), 50); return true;
      case 'nav.console': setTimeout(() => page.goto(`http://127.0.0.1:${cons.port}/`), 50); return true;
      default: throw new Error('no such call ' + method);
    }
  });
  await ctx.addInitScript(() => {
    window.HandsetAndroid = { post: (id, m, a) => window.__nodeCall(m, JSON.parse(a)).then((r) => window.__hsReply(id, true, r), (e) => window.__hsReply(id, false, String(e && e.message || e))) };
  });
  const shot = (n) => page.screenshot({ path: path.join(shots, n + '.png') });

  // 1. first run: nothing set up
  await page.goto('http://127.0.0.1:8099/shelf.html');
  await page.waitForSelector('text=Find the PS4');
  ok(true, 'first run asks for the PS4');
  await shot('app-1-setup');

  // 2. find it, pick it, land on the live page, sign in
  await page.click('text=Look on this Wi-Fi');
  await page.waitForSelector('.found');
  ok((await page.textContent('.found')).includes('127.0.0.1'), 'the search lists the PS4');
  await shot('app-2-found');
  await page.click('.found');
  await page.waitForURL(`http://127.0.0.1:${PORT}/**`, { timeout: 8000 });
  ok(true, 'it jumps into the live page once the PS4 answers');
  await page.waitForSelector('#code');
  await page.fill('#code', key);
  await page.waitForSelector('text=Games', { timeout: 8000 });

  // 3. the first sign-in makes the copy by itself
  await page.waitForFunction(() => document.querySelector('#slip') && /Copy refreshed/.test(document.querySelector('#slip').textContent), null, { timeout: 20000 });
  const lib1 = JSON.parse(store.get('library.json'));
  ok(lib1.games.length === 15, 'the copy holds all 15 titles (' + lib1.games.length + ')');
  const ember = lib1.games.find((g) => g.id === 'CUSA10007');
  ok(ember.appVer === '01.05' && ember.sysVer === '10.00' && ember.patch && ember.dlc.length === 2, 'versions, patch and add-ons are in the copy');
  ok([...store.keys()].filter((k) => k.startsWith('ic-')).length === 15, 'every title has its picture');
  await page.click('[data-go="500"]');
  await page.waitForSelector('text=Copy on this phone');
  await shot('app-3-console-copy');

  // 4. the shelf, with the PS4 on and with it off
  await page.click('button.btn:has-text("Open the shelf")');
  await page.waitForURL('http://127.0.0.1:8099/**');
  await page.waitForSelector('.game');
  await sleep(700);
  ok((await page.textContent('.stamp')).includes('PS4 is on'), 'the shelf says the PS4 is on');
  await page.click('[data-go="pick:CUSA10007"]');
  await sleep(500);
  ok((await page.textContent('.detail')).includes('01.05') && (await page.textContent('.detail')).includes('Ember Keep: Soundtrack'), 'the card shows version and add-on names');
  await shot('app-4-shelf-on');
  await page.fill('#gFind', 'night');
  await sleep(300);
  ok((await page.$$('.game')).length === 1, 'search narrows the list (' + (await page.$$('.game')).length + ')');
  await page.fill('#gFind', 'cafe');
  await sleep(300);
  ok((await page.$$('.game')).length === 1 && (await page.textContent('.game')).includes('Café'), 'typing "cafe" finds "Café Cosmos"');
  await page.fill('#gFind', '');

  await stopHost();
  await page.goto('about:blank');   // a same-address goto would only be a hash change and leave the old page alone
  await page.goto('http://127.0.0.1:8099/shelf.html#stay');
  await page.waitForSelector('.game');
  await page.waitForFunction(() => /not answering/i.test(document.querySelector('.stamp') ? document.querySelector('.stamp').textContent : ''), null, { timeout: 8000 }).catch(async (e) => { console.log('stamp now: ' + (await page.textContent('#top')) + ' | calls: ' + log.slice(-6).join(',')); throw e; });
  ok(true, 'with the PS4 off the shelf still shows, and says it is not answering');
  await sleep(500);
  const painted = await page.evaluate(() => { const c = document.querySelector('canvas[data-game]'); const d = c.getContext('2d').getImageData(0, 0, c.width, c.height).data; let n = 0; for (let i = 3; i < d.length; i += 4) if (d[i]) n++; return n; });
  ok(painted > 500, 'pictures are printed from the copy (' + painted + ' dots)');
  await shot('app-5-shelf-off');
  await page.click('[data-go="pick:CUSA10003"]');
  await sleep(400);
  await shot('app-6-shelf-off-card');

  // 5. something is removed on the console, then the copy is refreshed
  fs.rmSync(path.join(fake, 'user/app/CUSA10002'), { recursive: true });
  fs.rmSync(path.join(fake, 'user/appmeta/CUSA10002'), { recursive: true });
  fs.writeFileSync(path.join(fake, 'user/addcont/CUSA10001/DLC0003.dummy'), '');
  fs.mkdirSync(path.join(fake, 'user/addcont/CUSA10001/DLC0003'), { recursive: true });
  fs.writeFileSync(path.join(fake, 'user/addcont/CUSA10001/DLC0003/ac.pkg'), Buffer.alloc(700000));
  key = ''; await startHost();
  await page.click('[data-go="open"], text=Open Handset >> nth=0').catch(() => {});
  await page.goto(`http://127.0.0.1:${PORT}/#${key}`);
  await page.waitForSelector('text=Games');
  await page.click('[data-go="200"]');
  await page.waitForSelector('text=Your copy is behind', { timeout: 8000 });
  ok(true, 'the Games page says the copy is behind');
  await shot('app-7-copy-behind');
  await page.click('text=Refresh copy >> nth=0');
  await page.waitForFunction(() => /Copy refreshed/.test(document.querySelector('#slip').textContent), null, { timeout: 15000 });
  const lib2 = JSON.parse(store.get('library.json'));
  const gone = lib2.games.find((g) => g.id === 'CUSA10002');
  ok(lib2.games.length === 15 && gone && gone.gone, 'a removed title stays in the copy, marked gone');
  ok(lib2.games.find((g) => g.id === 'CUSA10001').dlc.length === 3, 'the new add-on shows in the copy');
  await page.click('[data-go="500"]');
  await page.waitForSelector('text=No longer on the PS4');
  await page.click('button.btn:has-text("Open the shelf")');
  await page.waitForURL('http://127.0.0.1:8099/**');
  await page.waitForSelector('.game.gone');
  await sleep(600);
  await shot('app-8-shelf-gone');

  // 6. the console is changed while a check of the old one is still out: the new one still gets looked at
  cons = { ip: '10.9.9.9', port: 7410 };
  await page.goto('about:blank');
  await page.goto('http://127.0.0.1:8099/shelf.html#stay');
  await page.waitForSelector('.game');
  await page.click('[data-go="setup"]');
  await page.fill('#ip', '127.0.0.1:99999');
  await page.click('[data-go="typed"]');
  ok(/port/.test(await page.textContent('#slip')) && page.url().startsWith('http://127.0.0.1:8099/'), 'a port that is not one is refused');
  await page.fill('#ip', '127.0.0.1');
  await page.click('[data-go="typed"]');
  await page.waitForURL(`http://127.0.0.1:${PORT}/**`, { timeout: 6000 }).then(() => ok(true, 'changing the console during a check still checks the new one'), () => ok(false, 'changing the console during a check still checks the new one'));

  // 7. a folder with more than 500 things says so, and the titles are filed by their base letter
  const inbox = path.join(fake, 'data/handset/inbox');
  for (let i = 0; i < 520; i++) fs.writeFileSync(path.join(inbox, 'f' + String(i).padStart(3, '0') + '.txt'), '');
  fs.writeFileSync(path.join(inbox, 'half.bin.part'), '');
  await page.waitForSelector('[data-go="300"]');
  await page.click('[data-go="300"]');
  await page.click('[data-go="330"]');
  await page.click('[data-go="dir:/data/handset/inbox"]');
  await page.waitForSelector('text=more are not listed', { timeout: 6000 }).then(() => ok(true, 'a folder with more than 500 things says so'), () => ok(false, 'a folder with more than 500 things says so'));
  ok((await page.$$eval('#bBody .ent .nm', (e) => e.map((x) => x.textContent))).every((n) => !/\.part$/.test(n)), 'half-sent files are not listed');
  const T = await page.evaluate(() => {
    const t = window.HandsetTitles;
    return { letters: ['Ünravel', 'Écran', "'Ember'", '10 Pins', 'ハンドセット', 'Zelda'].map((n) => t.letter(n)).join(''),
             order: ['Game 10', 'Game 2', 'Ünravel', 'Tetris', 'Vampyr', 'Écran', 'Eagle'].sort((a, b) => t.compare(a, b)).join(','),
             pokemon: t.matches({ name: 'Pokémon', id: 'CUSA00001' }, 'pokemon') && t.matches({ name: 'x', id: 'CUSA00001' }, 'cusa0000') && !t.matches({ name: 'Pokémon', id: 'CUSA00001' }, 'zelda') };
  });
  ok(T.letters === 'UEE##Z', 'titles are filed under their base letter (' + T.letters + ')');
  ok(T.order === 'Eagle,Écran,Game 2,Game 10,Tetris,Ünravel,Vampyr', 'titles sort with accents and numbers in order (' + T.order + ')');
  ok(T.pokemon, 'a title is found without its accents, and by its number');

  // 7b. the console side, called directly
  const base = `http://127.0.0.1:${PORT}`;
  const call = (pth, init) => fetch(`${base}${pth}${pth.includes('?') ? '&' : '?'}k=${key}`, init);
  const headBytes = await new Promise((res) => { const q = http.request({ host: '127.0.0.1', port: PORT, method: 'HEAD', path: `/api/get?k=${key}&p=/data/handset/inbox/save-backup.zip` }, (r) => { let n = 0; r.on('data', (d) => (n += d.length)); r.on('end', () => res(n)); }); q.end(); });
  ok(headBytes === 0, 'a HEAD request gets no body (' + headBytes + ' bytes)');
  const ghost = await call('/api/put?d=/data/handset/inbox&n=ghost.bin&o=5&t=10', { method: 'POST', body: 'abcde' });
  ok(ghost.status === 409 && !fs.existsSync(path.join(inbox, 'ghost.bin.part')), 'a later piece for a file that is not there leaves nothing behind');
  const longName = 'a'.repeat(230) + '.pkg';
  const put = await (await call('/api/put?d=/data/handset/inbox&n=' + longName + '&o=0&t=5', { method: 'POST', body: 'hello' })).json();
  ok(put.done && put.path.endsWith('.pkg') && put.path.split('/').pop().length <= 200, 'a long file name keeps its .pkg ending and the answer says where it went');
  const note = '日本語'.repeat(700);
  await call('/api/note', { method: 'POST', body: JSON.stringify({ text: note }) });
  const raw = Buffer.from(await (await call('/api/notes')).arrayBuffer());
  let utf8ok = true; try { new TextDecoder('utf-8', { fatal: true }).decode(raw); } catch (e) { utf8ok = false; }
  ok(utf8ok, 'a long note in Japanese is cut between characters');
  const rev1 = (await (await call('/api/state')).json()).rev;
  await call('/api/library'); await call('/api/library'); await call('/api/games?rescan=1');
  const rev2 = (await (await call('/api/state')).json()).rev;
  ok(rev1 === rev2, 'asking for the game list again is not a change (' + rev1 + ' then ' + rev2 + ')');

  // 7c. the console under the kind of load a phone really makes: a burst of picture requests, a picture too big to decode,
  // spare connections that never send a request, downloads that the phone drops half way, and a log that never holds the code
  const photos = path.join(fake, 'user/av_contents/photo/CUSA10001');
  cp.execFileSync('python3', ['-I', '-c', 'from PIL import Image; Image.effect_noise((4200, 3000), 60).convert("RGB").save("' + photos + '/huge.jpg", quality=80)']);
  fs.writeFileSync(path.join(fake, 'user/av_contents/video/CUSA10001/long.mp4'), Buffer.alloc(24 * 1024 * 1024, 7));
  const caps = (await (await call('/api/captures?kind=photo')).json()).items;
  const burst = await Promise.all(Array.from({ length: 40 }, (_, i) => call('/api/pic?p=' + encodeURIComponent(caps[i % caps.length].p)).then(async (r) => ({ s: r.status, n: (await r.arrayBuffer()).byteLength }))));
  ok(burst.length === 40 && burst.every((b) => b.s === 200 || b.s === 404), 'forty pictures asked for at once all get an answer (' + burst.filter((b) => b.s === 200).length + ' pictures, ' + burst.filter((b) => b.s === 404).length + ' none)');
  const huge = await call('/api/pic?p=' + encodeURIComponent('/user/av_contents/photo/CUSA10001/huge.jpg'));
  ok(huge.status === 404, 'a 12 million pixel picture is not decoded (' + huge.status + ')');
  const idle = Array.from({ length: 6 }, () => net.connect(PORT, '127.0.0.1'));
  await sleep(300);
  const t0 = Date.now();
  const st = await call('/api/state');
  ok(st.status === 200 && Date.now() - t0 < 2000, 'six idle connections do not stop the page being served (' + (Date.now() - t0) + ' ms)');
  idle.forEach((c) => c.destroy());
  for (let i = 0; i < 20; i++) {
    await new Promise((res) => { const c = net.connect(PORT, '127.0.0.1', () => { c.write(`GET /api/get?k=${key}&p=/user/av_contents/video/CUSA10001/long.mp4 HTTP/1.1\r\nHost: x\r\nRange: bytes=0-\r\n\r\n`); }); c.once('data', () => { c.resetAndDestroy ? c.resetAndDestroy() : c.destroy(); res(); }); c.on('error', () => res()); });
  }
  const after = await call('/api/state');
  ok(after.status === 200, 'twenty downloads dropped half way leave the console running');
  const logText = fs.readFileSync(path.join(fake, 'data/handset/handset.log'), 'utf8');
  ok(/web \d+ \([\d.]+\): GET \/api\/pic\?/.test(logText) && !logText.split('\n').filter((l) => /\] web |web \d+ \(/.test(l)).some((l) => l.includes(key)), 'the log says what was asked, and never the code');
  ok(/first connection: receive timeout 0, send timeout 0/.test(logText), 'the socket options are accepted');
  fs.unlinkSync(path.join(photos, 'huge.jpg')); fs.unlinkSync(path.join(fake, 'user/av_contents/video/CUSA10001/long.mp4'));

  // 8. what the sign-in page says: a remembered code that stopped working is not a "wrong" code, and a lockout says so
  await page.close();   // its polling is signed in from the same address, and every good request clears the count of wrong ones
  const ctx2 = await browser.newContext({ ...devices['iPhone 13'] });
  const p2 = await ctx2.newPage();
  await p2.addInitScript(() => { try { localStorage.setItem('hs.k', '000000'); } catch (e) {} });
  await p2.goto(`http://127.0.0.1:${PORT}/`);
  await p2.waitForSelector('#code');
  ok(/restarted/i.test(await p2.textContent('.note.err')), 'a code remembered from last time that no longer works says Handset was restarted');
  await p2.fill('#code', '111111');
  await p2.waitForFunction(() => /wrong/.test((document.querySelector('.note.err') || {}).textContent || ''), null, { timeout: 5000 });
  ok(/That code is wrong/.test(await p2.textContent('.note.err')), 'a code just typed that is wrong says so');
  for (let i = 0; i < 8; i++) { await p2.fill('#code', String(222222 + i)); await sleep(250); }
  await p2.waitForFunction(() => /Too many/.test((document.querySelector('.note.err') || {}).textContent || ''), null, { timeout: 5000 }).then(() => ok(true, 'after eight wrong codes the page says to wait'), async () => ok(false, 'after eight wrong codes the page says to wait (the page says: ' + await p2.textContent('.note.err').catch(() => 'nothing') + ')'));
  await ctx2.close();

  ok(errors.length === 0, 'no script errors' + (errors.length ? ': ' + errors.slice(0, 3).join(' | ') : ''));
  await browser.close(); site.close(); await stopHost();
  console.log(failed ? failed + ' check(s) failed' : 'all checks passed');
  process.exit(failed ? 1 : 0);
})().catch(async (e) => { console.error(e); try { await stopHost(); } catch (x) {} process.exit(1); });
