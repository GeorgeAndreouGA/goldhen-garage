/* Handset, the phone side: a printed programme guide for the PS4 in front of you.
   Pages: 100 front, 200 games, 300 files (310 send, 320 pictures and clips, 330 browse), 400 notes, 500 console. */
(function () {
'use strict';

// ---------------------------------------------------------------- basics
var DAYS = ['Sun', 'Mon', 'Tue', 'Wed', 'Thu', 'Fri', 'Sat'];
var MONTHS = ['Jan', 'Feb', 'Mar', 'Apr', 'May', 'Jun', 'Jul', 'Aug', 'Sep', 'Oct', 'Nov', 'Dec'];
var $ = function (id) { return document.getElementById(id); };
var pg = $('pg'), tabs = $('tabs'), pick = $('pick'), sig = $('sig'), slip = $('slip'), T = window.HandsetTitles;

function esc(s) { return String(s).replace(/[&<>"']/g, function (c) { return {'&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;'}[c]; }); }
function two(n) { return (n < 10 ? '0' : '') + n; }
function size(n) { var u = ['B', 'KB', 'MB', 'GB', 'TB'], i = 0; while (n >= 1024 && i < 4) { n /= 1024; i++; } return i === 0 ? n + ' B' : (n >= 100 ? n.toFixed(0) : n.toFixed(1)) + ' ' + u[i]; }
function when(ts) { var d = new Date(ts * 1000); return d.getDate() + ' ' + MONTHS[d.getMonth()] + ', ' + two(d.getHours()) + ':' + two(d.getMinutes()); }
function hm(ts) { var d = new Date(ts * 1000); return two(d.getHours()) + ':' + two(d.getMinutes()); }
function plural(n, one, many) { return n + ' ' + (n === 1 ? one : many || one + 's'); }
function dayOfYear(d) { return Math.floor((d - new Date(d.getFullYear(), 0, 0)) / 86400000); }

// ---------------------------------------------------------------- sections
var SECS = {
  100: {sec: 'front', tab: 100, letter: 'A', name: 'Front'},
  200: {sec: 'games', tab: 200, letter: 'B', name: 'Games'},
  300: {sec: 'files', tab: 300, letter: 'C', name: 'Files'},
  310: {sec: 'files', tab: 300, letter: 'C', name: 'Send'},
  320: {sec: 'files', tab: 300, letter: 'C', name: 'Pictures'},
  330: {sec: 'files', tab: 300, letter: 'C', name: 'Browse'},
  400: {sec: 'notes', tab: 400, letter: 'D', name: 'Notes'},
  500: {sec: 'console', tab: 500, letter: 'E', name: 'Console'}
};
var TABS = [[100, 'Front', '#1b1a17'], [200, 'Games', '#c5361e'], [300, 'Files', '#21489a'], [400, 'Notes', '#2b7649'], [500, 'Console', '#1b1a17']];
var page = 100;

function head(letter, right, title, deck) {
  return '<header class="head"><div class="kicker"><span>Section ' + letter + '</span><span>' + esc(right || '') + '</span></div><h1>' + esc(title) + '</h1>' + (deck ? '<p class="deck">' + esc(deck) + '</p>' : '') + '</header>';
}
function leader(k, v, small) { return '<div class="leader"><span class="k">' + esc(k) + '</span><span class="dot"></span><span class="v' + (small ? ' s' : '') + '">' + esc(v) + '</span></div>'; }

// ---------------------------------------------------------------- printing pictures
// pictures are fetched one or two at a time (the console makes each one on request) and kept for the next time the list is drawn
var picCache = {}, picQueue = [], picBusy = 0, picObs = null;
function picKey(cv) { return cv.dataset.game ? 'g:' + cv.dataset.game : 'p:' + cv.dataset.cap; }
function paintPics(root) {
  var cvs = Array.prototype.slice.call(root.querySelectorAll('canvas[data-game], canvas[data-cap]'));
  var need = [];
  cvs.forEach(function (cv) {
    var k = picKey(cv);
    if (picCache[k] && picCache[k] !== 'none') printPic(cv, picCache[k], +cv.dataset.pitch || 3);
    else if (!picCache[k]) need.push(cv);
  });
  if (picObs) picObs.disconnect();
  if ('IntersectionObserver' in window) {
    picObs = new IntersectionObserver(function (es) { es.forEach(function (e) { if (e.isIntersecting) { picObs.unobserve(e.target); queuePic(e.target); } }); }, {rootMargin: '300px'});
    need.forEach(function (cv) { picObs.observe(cv); });
  } else need.forEach(queuePic);
}
function queuePic(cv) { picQueue.push(cv); picPump(); }
function picPump() {
  if (picBusy >= 2 || !picQueue.length) return;
  var cv = picQueue.shift(), k = picKey(cv);
  if (!document.body.contains(cv) || picCache[k]) { if (picCache[k] && picCache[k] !== 'none' && document.body.contains(cv)) printPic(cv, picCache[k], +cv.dataset.pitch || 3); return picPump(); }
  picBusy++;
  apiBin('/api/pic', cv.dataset.game ? {game: cv.dataset.game} : {p: cv.dataset.cap}).then(function (buf) {
    picCache[k] = buf;
    if (document.body.contains(cv)) printPic(cv, buf, +cv.dataset.pitch || 3);
  }, function () { picCache[k] = 'none'; }).then(function () { picBusy--; picPump(); });
}

// ---------------------------------------------------------------- talking to the console
var appVersion = '1.06', KEY = '', typedKey = false, offline = false, authFail = '', state = {rev: 0, events: [], transfers: [], phones: 0, launching: '', games: 0, notes: 0};
function loadKey() {
  var m = /^#?(\d{6})$/.exec(location.hash || '');
  if (m) { KEY = m[1]; typedKey = true; try { localStorage.setItem('hs.k', KEY); } catch (e) {} history.replaceState(null, '', location.pathname); }
  else { try { KEY = localStorage.getItem('hs.k') || ''; } catch (e) {} }
}
function urlFor(path, params) {
  var q = [];
  for (var k in (params || {})) q.push(encodeURIComponent(k) + '=' + encodeURIComponent(params[k]));
  q.push('k=' + KEY);
  return path + '?' + q.join('&');
}
function setOffline(v) { if (offline === v) return; offline = v; sig.hidden = !v; }
// Every question gets a time limit: a PS4 that has suspended Handset still takes the connection and then says nothing, for ever.
function limit(o, ms) {
  if (!window.AbortController) return function () {};
  var c = new AbortController(), t = setTimeout(function () { c.abort(); }, ms);
  o.signal = c.signal;
  return function () { clearTimeout(t); };
}
function noAnswer() { setOffline(true); throw new Error('The PS4 did not answer.'); }
function api(path, params, body) {
  var o = {cache: 'no-store'};
  if (body !== undefined) { o.method = 'POST'; o.body = typeof body === 'string' ? body : JSON.stringify(body); o.headers = {'Content-Type': 'application/json'}; }
  var over = limit(o, path === '/api/state' ? 5000 : 60000);
  var p = fetch(urlFor(path, params), o).then(function (r) {
    return r.json().catch(function () { return {ok: false, err: 'bad answer (' + r.status + ')'}; }).then(function (j) {
      setOffline(false);
      if (r.status === 401) { signedOut(typedKey ? 'That code is wrong.' : 'Handset was restarted, so there is a new code. Type the one on the TV.'); throw new Error('wrong code'); }
      typedKey = false;   // the code has been accepted: if it stops working later, the PS4 was restarted
      if (!j.ok) throw new Error(j.err || ('error ' + r.status));
      return j;
    });
  }, noAnswer);
  p.then(over, over);
  return p;
}
function apiBin(path, params) {
  var o = {}, over = limit(o, 60000);
  var p = fetch(urlFor(path, params), o).then(function (r) { setOffline(false); if (!r.ok) throw new Error('no picture'); return r.arrayBuffer(); }, noAnswer);
  p.then(over, over);
  return p;
}

// ---------------------------------------------------------------- masthead, tabs, paging
function drawMast() {
  var d = new Date();
  $('date').textContent = DAYS[d.getDay()] + ' ' + d.getDate() + ' ' + MONTHS[d.getMonth()];
}
function drawTabs() {
  var cur = SECS[page].tab, rcv = (state.transfers || []).filter(function (t) { return !t.fin && !t.fail; }).length, h = '<div class="in">';
  TABS.forEach(function (t) {
    h += '<button class="tab" style="--c:' + t[2] + '" data-go="' + t[0] + '"' + (t[0] === cur ? ' aria-current="page"' : '') + '>' + esc(t[1]) + (t[0] === 300 && rcv ? '<span class="badge">' + rcv + '</span>' : '') + '</button>';
  });
  tabs.innerHTML = h + '</div>';
}
function go(p) {
  p = +p;
  if (!SECS[p]) return;
  if (!KEY) p = 100;
  page = p;
  document.body.setAttribute('data-sec', KEY ? SECS[p].sec : 'front');
  drawTabs(); drawMast();
  window.scrollTo(0, 0);
  render();
}

// ---------------------------------------------------------------- the big masthead (front page and sign-in)
function flag() {
  var d = new Date();
  return '<div class="flag"><div class="flag-top"><span>No. ' + dayOfYear(d) + '</span><span>' + DAYS[d.getDay()] + ' ' + d.getDate() + ' ' + MONTHS[d.getMonth()] + ' ' + d.getFullYear() + '</span><span>Free</span></div>' +
         '<div class="flag-title" id="flagt">Handset</div><div class="flag-sub">The PlayStation 4 remote for your phone</div></div>';
}
function fitFlag() {   // as wide as the page allows, whatever the phone
  var el = $('flagt');
  if (!el) return;
  el.style.fontSize = '100px';
  var box = el.parentNode.clientWidth, w = el.scrollWidth || el.getBoundingClientRect().width;
  if (w > 0) el.style.fontSize = Math.min(230, Math.floor(100 * box / w * 0.995)) + 'px';
}

// ---------------------------------------------------------------- sign in
function signedOut(msg) {
  KEY = ''; authFail = msg || '';
  try { localStorage.removeItem('hs.k'); } catch (e) {}
  page = 100; document.body.setAttribute('data-sec', 'front'); render(); drawTabs();
}
function signInPage() {
  var h = flag();
  h += '<p class="lede" style="margin-bottom:0">Look at the TV. The six figures in the red box are the code, and scanning the picture beside them signs you in without typing.</p>';
  h += '<label class="code"><input id="code" type="text" inputmode="numeric" pattern="[0-9]*" maxlength="6" autocomplete="one-time-code" autocorrect="off" aria-label="Code from the TV"><div class="cells" id="cells">';
  for (var i = 0; i < 6; i++) h += '<span class="cell"></span>';
  h += '</div></label>';
  if (authFail) h += '<p class="note err" style="margin:6px 0 0">' + esc(authFail) + '</p>';
  h += '<button class="btn ink block framed" style="margin-top:16px" data-go="signin">Open the guide</button>';
  h += '<p class="colophon">Handset ' + esc(appVersion) + '. Phone and console must be on the same network.</p>';
  return h;
}
function paintCode() {
  var inp = $('code'), cells = $('cells');
  if (!inp || !cells) return;
  var v = inp.value.replace(/\D/g, '').slice(0, 6), focus = document.activeElement === inp;
  Array.prototype.forEach.call(cells.children, function (c, i) {
    c.textContent = v[i] || '';
    c.className = 'cell' + (v[i] ? ' has' : '') + (focus && i === Math.min(v.length, 5) ? ' on' : '');
  });
}

// ---------------------------------------------------------------- 100 front
function frontPage() {
  var h = flag();
  h += '<p class="lede">Your phone is the remote for the PS4 in front of you: start a game, send it a file, pull off a screenshot, leave a note on the TV.</p>';
  var rcv = (state.transfers || []).filter(function (t) { return !t.fin && !t.fail; }).length;
  var items = [
    [200, 'Games', 'Start anything that is installed', state.games ? plural(state.games, 'title') : ''],
    [300, 'Files', 'Send to the PS4, or fetch pictures and clips', rcv ? rcv + ' arriving' : ''],
    [400, 'Notes', 'Type here, read it on the TV, and back', state.notes ? plural(state.notes, 'note') : ''],
    [500, 'Console', 'Space left, who is connected, a new code', '']
  ], colour = {200: 'var(--red)', 300: 'var(--blue)', 400: 'var(--green)', 500: 'var(--ink)'};
  h += '<h2 class="sub" style="color:var(--ink)">In this issue</h2><ul class="toc">';
  items.forEach(function (it) {
    h += '<li style="--c:' + colour[it[0]] + '"><button data-go="' + it[0] + '"><i></i><span class="t">' + it[1] + '</span><span class="n">' + esc(it[3]) + '</span><span class="d">' + esc(it[2]) + '</span></button></li>';
  });
  h += '</ul><div class="stop"><h3>Stop press</h3>';
  var ev = (state.events || []).slice(-3).reverse();
  if (!ev.length) h += '<p class="empty">Nothing yet.</p>';
  ev.forEach(function (e) { h += '<p><time>' + hm(e.t) + '</time>' + esc(e.s) + '</p>'; });
  h += '</div><p class="colophon">Keep Handset open on the TV. The PS4 pauses an app the moment you leave it, and the page stops answering.</p>';
  return h;
}

// ---------------------------------------------------------------- 200 games
var games = null, gamesErr = '', gFilter = '', gSel = '', gLaunch = null;
function loadGames() {
  api('/api/games').then(function (j) { games = j.games.slice().sort(function (a, b) { return T.compare(a.name, b.name); }); gamesErr = ''; if (page === 200) renderGames(); },
                          function (e) { gamesErr = e.message; if (page === 200) renderGames(); });
}
function gamesPage() {
  return '<div id="gHead"></div><div class="find"><label for="gFind">Find</label><input id="gFind" type="search" autocomplete="off" autocapitalize="off" autocorrect="off" spellcheck="false" placeholder="a title or its number" value="' + esc(gFilter) + '"></div><div id="gList"></div>';
}
function renderGames() {
  var hd = $('gHead'), list = $('gList');
  if (!hd) return;
  var q = gFilter.trim(), shown = (games || []).filter(function (g) { return T.matches(g, q); });
  hd.innerHTML = head('B', games ? (q ? shown.length + ' of ' + games.length : plural(games.length, 'title')) : '', 'Games', 'Tap one to start it.');
  var h = copyBanner();
  if (gLaunch) {
    if (gLaunch.state === 'sent') h += '<div class="press"><h2>On its way</h2><p>Starting ' + esc(gLaunch.name) + '. The PS4 closes Handset while a game runs. Open Handset again from the home screen to come back here.</p></div>';
    else h += '<div class="press bad"><h2>Would not start</h2><p>' + esc(gLaunch.name) + ': ' + esc(gLaunch.err) + '</p></div>';
  }
  if (!games && !gamesErr) h += '<p class="empty dots">Looking for games</p>';
  if (gamesErr) h += '<p class="empty err">' + esc(gamesErr) + '</p>';
  if (games && !shown.length) h += '<p class="empty">' + (games.length ? 'Nothing matches that.' : 'No games found. Is anything installed?') + '</p>';
  var last = '', letters = games && games.length > 8;
  shown.forEach(function (g) {
    var L = T.letter(g.name);
    if (letters && L !== last) { h += '<div class="letter">' + L + '</div>'; last = L; }
    var sel = gSel === g.id;
    h += '<button class="game' + (sel ? ' sel' : '') + '" data-go="pick:' + esc(g.id) + '"><span class="ic"><canvas data-game="' + esc(g.id) + '" data-pitch="3.1"></canvas></span><span><span class="nm" style="display:block">' + esc(g.name) + '</span><span class="id" style="display:block">' + esc(g.id) + '</span></span><span class="chev"></span></button>';
    if (sel) h += '<div class="ask"><p>Start <b>' + esc(g.name) + '</b>? The PS4 closes Handset while it runs.</p><div class="btns"><button class="btn" data-go="launch:' + esc(g.id) + '">Start it</button><button class="btn alt" data-go="unpick">Not now</button></div></div>';
  });
  list.innerHTML = h;
  paintPics(list);
}

// ---------------------------------------------------------------- 300 files
function filesPage() {
  var rcv = (state.transfers || []).filter(function (t) { return !t.fin && !t.fail; }).length;
  var h = head('C', rcv ? rcv + ' arriving' : '', 'Files', 'Between this phone and the console.');
  h += '<ul class="toc" style="margin-top:6px;--c:var(--blue)">';
  [[310, 'Send', 'Pick files on this phone and post them to the PS4'], [320, 'Pictures', 'Screenshots and clips, onto this phone'], [330, 'Browse', 'Other folders and USB drives']].forEach(function (it) {
    h += '<li><button data-go="' + it[0] + '"><i></i><span class="t">' + it[1] + '</span><span class="n"></span><span class="d">' + esc(it[2]) + '</span></button></li>';
  });
  return h + '</ul>';
}

// ---------------------------------------------------------------- 310 send
var roots = null, destId = 'inbox', uploads = [], upRunning = false, upSeq = 0;
function writable() { return (roots || []).filter(function (x) { return x.write; }); }
function destRoot() { var r = (roots || []).filter(function (x) { return x.id === destId; })[0]; return r || writable()[0]; }
function loadRoots() {
  api('/api/roots').then(function (j) { roots = j.roots; if (page === 310) renderSend(); if (page === 330) renderBrowse(); if (page === 500) renderConsole(); }, function () {});
}
function sendPage() { return '<div id="sHead"></div><div id="sBody"></div><div id="sList"></div>'; }
function renderSend() {
  var hd = $('sHead'), body = $('sBody');
  if (!hd) return;
  hd.innerHTML = head('C', '', 'Send', 'Pick files on this phone. They arrive on the PS4.');
  var cur = destRoot(), h = '<div class="coupon"><h3>Deliver to</h3>';
  if (!roots) h += '<p class="empty dots">Asking the console</p>';
  writable().forEach(function (r) {
    h += '<button class="tick" role="checkbox" aria-checked="' + (cur && cur.id === r.id) + '" data-go="dest:' + esc(r.id) + '"><span class="box"></span><span><span class="nm" style="display:block">' + esc(r.label) + '</span><span class="pa" style="display:block">' + esc(r.path) + '</span></span><span class="fr">' + (r.free ? size(r.free) + ' free' : '') + '</span></button>';
  });
  h += '</div><button class="btn block framed" data-go="choose">Choose files</button><p class="note" style="margin:10px 0 0">Keep this page open while they go.</p>';
  body.innerHTML = h;
  renderUploads();
}
function renderUploads() {
  var list = $('sList');
  if (!list) return;
  var h = '<h2 class="sub">Sent</h2>';
  if (!uploads.length) h += '<p class="empty" style="padding-top:6px">Nothing yet. If you send a .pkg you can install it from here once it has arrived.</p>';
  uploads.slice().reverse().forEach(function (u) {
    var frac = u.size ? u.sent / u.size : 1, bad = u.state === 'fail';
    h += '<div class="xfer"><div class="nm">' + esc(u.name) + '</div><div class="meter' + (bad ? ' bad' : '') + '"><i style="width:' + Math.round(frac * 1000) / 10 + '%"></i></div>';
    var left = u.state === 'queued' ? 'Waiting' : u.state === 'sending' ? Math.floor(frac * 100) + '%, ' + size(u.sent) + ' of ' + size(u.size) : u.state === 'done' ? '<b>Received</b>, ' + size(u.size) : '<b style="color:var(--red)">Failed</b>';
    h += '<div class="st"><span>' + (u.state === 'sending' || u.state === 'queued' ? esc(left) : left) + '</span><span>' + (u.state === 'sending' && u.speed ? esc(size(u.speed)) + '/s' : '') + '</span></div>';
    if (bad) h += '<p class="note err" style="margin:6px 0 0">' + esc(u.err) + '</p><div class="btns"><button class="btn" data-go="retry:' + u.id + '">Try again</button><button class="btn alt" data-go="drop:' + u.id + '">Drop it</button></div>';
    if (u.state === 'done' && /\.pkg$/i.test(u.name)) h += '<div class="btns"><button class="btn" style="--sec:var(--green)" data-go="install:' + esc(u.path) + '">Install on the PS4</button></div>';
    h += '</div>';
  });
  list.innerHTML = h;
}
var CHUNK = 2 * 1024 * 1024;
function xhrChunk(u, off, end) {
  return new Promise(function (resolve, reject) {
    var x = new XMLHttpRequest();
    x.open('POST', urlFor('/api/put', {d: u.dest, n: u.name, o: off, t: u.size}));
    x.responseType = 'json';
    x.timeout = 60000;
    x.upload.onprogress = function (e) { u.sent = off + e.loaded; var now = performance.now(); u.samples.push([now, u.sent]); while (u.samples.length > 2 && now - u.samples[0][0] > 4000) u.samples.shift(); var s = u.samples[0], d = (now - s[0]) / 1000; u.speed = d > 0.3 ? (u.sent - s[1]) / d : u.speed; throttledRender(); };
    x.onload = function () { var j = x.response || {}; resolve({status: x.status, j: j}); };
    x.onerror = function () { reject(new Error('the connection dropped')); };
    x.ontimeout = function () { reject(new Error('timed out')); };
    x.send(u.file.slice(off, end));
  });
}
var renderPending = false;
function throttledRender() { if (renderPending) return; renderPending = true; setTimeout(function () { renderPending = false; if (page === 310) renderUploads(); }, 250); }
function sleep(ms) { return new Promise(function (r) { setTimeout(r, ms); }); }
function sendOne(u) {
  u.state = 'sending'; u.err = ''; u.samples = [[performance.now(), u.sent || 0]]; renderUploads();
  var off = u.sent || 0, fails = 0;
  function step() {
    if (u.size > 0 && off >= u.size) off = Math.max(0, u.size - CHUNK);   // it all arrived but was never finished: the last piece goes again
    var end = Math.min(u.size, off + CHUNK);
    return xhrChunk(u, off, end).then(function (r) {
      if (r.status === 200) {
        off = end; u.sent = off;
        if (r.j && r.j.path) u.path = r.j.path;
        if (end >= u.size) return r.j && r.j.done ? undefined : resync('the PS4 did not finish the file');
        fails = 0; return step();
      }
      var msg = (r.j && r.j.err) || ('error ' + r.status);
      if (r.status === 409 || r.status >= 500 && r.status !== 507) return resync(msg);
      throw new Error(msg);
    }, function (e) { return resync(e.message); });
  }
  function resync(msg) {
    if (++fails > 6) throw new Error(msg);
    return sleep(800 * fails).then(function () { return api('/api/put/status', {d: u.dest, n: u.name, t: u.size}); }).then(function (st) {
      off = Math.min(st.have, u.size); if (off > (u.sent || 0) + CHUNK) off = u.sent || 0; u.sent = off; return step();
    }, function () { return resync(msg); });
  }
  return step().then(function () { u.state = 'done'; u.sent = u.size; if (!u.path) u.path = u.dest.replace(/\/$/, '') + '/' + u.name; }, function (e) { u.state = 'fail'; u.err = e.message; });
}
function pump() {
  if (upRunning) return;
  var next = uploads.filter(function (u) { return u.state === 'queued'; })[0];
  if (!next) return;
  upRunning = true;
  sendOne(next).then(function () { upRunning = false; renderUploads(); drawTabs(); pump(); });
}
// iPhones call many different pictures "image.jpg": each gets its own name, so that one does not take another's place.
function nameFor(f, dest, batch) {
  var m = /^(.*?)(\.[^.]*)?$/.exec(f.name), name = f.name, i = 2;
  while (batch[name] || uploads.some(function (u) { return u.dest === dest && u.name === name && (u.size !== f.size || u.file.lastModified !== f.lastModified); })) name = m[1] + ' (' + (i++) + ')' + (m[2] || '');
  batch[name] = true;
  return name;
}
function addFiles(files, asked) {
  var list = Array.prototype.slice.call(files), r = destRoot(), batch = {};
  if (!r) {   // picked before the PS4 had said where files can go: ask, then carry on
    if (asked) return flash('There is nowhere on the PS4 to put files.', true);
    api('/api/roots').then(function (j) { roots = j.roots; addFiles(list, true); if (page === 310) renderSend(); }, function () { flash('The PS4 did not answer, so nothing was sent. Choose the files again.', true); });
    return;
  }
  list.forEach(function (f) {
    uploads.push({id: ++upSeq, file: f, name: nameFor(f, r.path, batch), size: f.size, dest: r.path, destLabel: r.label, sent: 0, state: 'queued', err: '', samples: [], speed: 0, path: ''});
  });
  renderUploads(); pump();
}

// ---------------------------------------------------------------- 320 pictures and clips
var capKind = 'photo', caps = null, capErr = '', capSeq = 0;
function loadCaps() {
  var n = ++capSeq;   // an answer that comes after another question has been asked is thrown away
  caps = null; capErr = '';
  api('/api/captures', {kind: capKind}).then(function (j) { if (n !== capSeq) return; caps = j.items; if (page === 320) renderCaps(); }, function (e) { if (n !== capSeq) return; capErr = e.message; if (page === 320) renderCaps(); });
}
function capsPage() { return '<div id="cBody"></div>'; }
function renderCaps() {
  var el = $('cBody');
  if (!el) return;
  var h = head('C', caps ? caps.length + ' newest' : '', 'Pictures & clips', 'Screenshots and video clips from the console, newest first.');
  h += '<div class="seg"><button data-go="kind:photo" aria-pressed="' + (capKind === 'photo') + '">Pictures</button><button data-go="kind:video" aria-pressed="' + (capKind === 'video') + '">Clips</button></div>';
  if (!caps && !capErr) h += '<p class="empty dots">Looking</p>';
  if (capErr) h += '<p class="empty err">' + esc(capErr) + '</p>';
  if (caps && !caps.length) h += '<p class="empty">Nothing here yet. Press the SHARE button on the controller to take a screenshot.</p>';
  h += '<div class="sheet">';
  (caps || []).forEach(function (c) {
    h += '<div class="cap"><div class="im' + (c.v ? ' clip' : '') + '">' + (c.v ? '' : '<canvas data-cap="' + esc(c.p) + '" data-pitch="2.6"></canvas>') + '</div>' +
         '<div class="cn">' + esc(c.n.replace(/\.[^.]+$/, '')) + '</div><div class="cp">' + when(c.t) + ', ' + size(c.s) + '</div>' +
         '<div class="acts"><a class="link" href="' + esc(urlFor('/api/get', {p: c.p, dl: 1})) + '" download>Save</a><a class="link plain" href="' + esc(urlFor('/api/get', {p: c.p})) + '" target="_blank" rel="noopener">View</a></div></div>';
  });
  el.innerHTML = h + '</div>';
  paintPics(el);
}

// ---------------------------------------------------------------- 330 browse
var browsePath = '', browseSel = '', browseDel = '', browseItems = null, browseMore = 0, browseErr = '', dirSeq = 0;
function loadDir(p) {
  var n = ++dirSeq;
  browsePath = p; browseSel = ''; browseDel = ''; browseItems = null; browseMore = 0; browseErr = '';
  renderBrowse();
  if (!p) { loadRoots(); return; }
  api('/api/ls', {d: p}).then(function (j) { if (n !== dirSeq) return; browseItems = j.items; browseMore = j.more || 0; if (page === 330) renderBrowse(); }, function (e) { if (n !== dirSeq) return; browseErr = e.message; if (page === 330) renderBrowse(); });
}
function browsePage() { return '<div id="bBody"></div>'; }
function deletable(p) { return p.indexOf('/data/handset/inbox/') === 0 || p.indexOf('/data/pkg/') === 0; }
function renderBrowse() {
  var el = $('bBody');
  if (!el) return;
  var h = '';
  if (!browsePath) {
    h += head('C', 'folders', 'Browse', 'The places Handset is allowed to reach.');
    if (!roots) h += '<p class="empty dots">Asking the console</p>';
    (roots || []).forEach(function (r) {
      h += '<button class="ent dir" data-go="dir:' + esc(r.path) + '"><span class="nm">' + esc(r.label) + '</span><span class="me">' + esc(r.path) + ', ' + (r.write ? (r.free ? size(r.free) + ' free' : 'writable') : 'read only') + '</span></button>';
    });
  } else {
    var up = browsePath.replace(/\/[^\/]+$/, ''), isRoot = (roots || []).some(function (r) { return r.path === browsePath; });
    h += head('C', browseItems ? plural(browseItems.length, 'item') : '', 'Browse', '');
    h += '<button class="back" data-go="' + (isRoot ? 'dir:' : 'dir:' + esc(up || '/')) + '">Back</button><div class="crumb" style="margin-top:0;padding-bottom:6px">' + esc(browsePath) + '</div>';
    if (!browseItems && !browseErr) h += '<p class="empty dots">Reading the folder</p>';
    if (browseErr) h += '<p class="empty err">' + esc(browseErr) + '</p>';
    if (browseItems && !browseItems.length) h += '<p class="empty">Empty.</p>';
    if (browseItems && browseMore) h += '<p class="note" style="margin:6px 0">Showing the first ' + browseItems.length + ' items. ' + browseMore + ' more are not listed.</p>';
    (browseItems || []).forEach(function (it) {
      var full = browsePath.replace(/\/$/, '') + '/' + it.n, sel = browseSel === full;
      if (it.d) { h += '<button class="ent dir" data-go="dir:' + esc(full) + '"><span class="nm">' + esc(it.n) + '</span></button>'; return; }
      h += '<button class="ent' + (sel ? ' sel' : '') + (/\.pkg$/i.test(it.n) ? ' pkg' : '') + '" data-go="sel:' + esc(full) + '"><span class="nm">' + esc(it.n) + '</span><span class="me" style="display:block">' + size(it.s) + (it.t ? ', ' + when(it.t) : '') + '</span></button>';
      if (sel && browseDel === full) h += '<div class="acts-row"><p class="note" style="margin:0 0 4px">Delete it from the PS4 for good?</p><div class="btns"><button class="btn red" data-go="delyes:' + esc(full) + '">Yes, delete</button><button class="btn alt" data-go="delno">No</button></div></div>';
      else if (sel) {
        h += '<div class="acts-row"><div class="btns" style="margin-top:4px"><button class="btn" data-go="save:' + esc(full) + '">Save</button>';
        if (/\.pkg$/i.test(it.n)) h += '<button class="btn" style="--sec:var(--green)" data-go="install:' + esc(full) + '">Install</button>';
        if (deletable(full)) h += '<button class="btn alt" data-go="del:' + esc(full) + '">Delete</button>';
        h += '</div></div>';
      }
    });
  }
  el.innerHTML = h;
}

// ---------------------------------------------------------------- 400 notes
var notes = null, notesErr = '', draft = '', noteMsg = '';
function loadNotes() {
  api('/api/notes').then(function (j) { notes = j.notes; notesErr = ''; if (page === 400) renderNotes(); }, function (e) { notesErr = e.message; if (page === 400) renderNotes(); });
}
function notesPage() {
  return head('D', notes ? plural(notes.length, 'note') : '', 'Notes', 'Write one here and it shows on the TV. The ones written on the PS4 turn up here.') +
         '<textarea id="draft" class="pad" placeholder="Something for the TV..." maxlength="4000">' + esc(draft) + '</textarea>' +
         '<div class="btns"><button class="btn" data-go="note">Send to the TV</button><button class="btn alt" style="flex:.6" data-go="clear">Clear</button></div><div id="nMsg"></div><div id="nList"></div>';
}
function renderNotes() {
  var list = $('nList'), msg = $('nMsg');
  if (!list) return;
  msg.innerHTML = noteMsg ? '<p class="note' + (noteMsg.indexOf('Sent') === 0 || noteMsg.indexOf('Copied') === 0 ? '' : ' err') + '" style="margin:10px 0 0">' + esc(noteMsg) + '</p>' : '';
  var h = '';
  if (notesErr) h += '<p class="empty err">' + esc(notesErr) + '</p>';
  if (notes && !notes.length) h += '<p class="empty">Nothing yet. What you send shows up on the TV, and what is written on the PS4 shows up here.</p><p class="note">Handset can not type into a game. The PlayStation app on your phone can.</p>';
  (notes || []).forEach(function (n) {
    h += '<div class="ad' + (n.phone ? '' : ' tv') + '"><div class="tp"><span>' + (n.phone ? 'From this phone' : 'From the PS4') + '</span><span>' + hm(n.t) + '</span></div><div class="tx">' + esc(n.text) + '</div><div class="ft"><button data-go="copy:' + n.id + '">Copy</button><button data-go="delnote:' + n.id + '">Delete</button></div></div>';
  });
  list.innerHTML = h;
}
function copyText(s) {
  var ta = document.createElement('textarea');
  ta.value = s; ta.style.cssText = 'position:fixed;left:-9999px;top:0;font-size:16px';
  document.body.appendChild(ta); ta.focus(); ta.select(); ta.setSelectionRange(0, s.length);
  var ok = false;
  try { ok = document.execCommand('copy'); } catch (e) {}
  document.body.removeChild(ta);
  return ok;
}

// ---------------------------------------------------------------- 500 console
var status = null;
function loadStatus() { api('/api/status').then(function (j) { status = j; if (page === 500) renderConsole(); }, function () {}); loadRoots(); }
function consolePage() { return '<div id="kBody"></div>'; }
function renderConsole() {
  var el = $('kBody');
  if (!el) return;
  var h = head('E', status ? status.ip : '', 'Console', 'Facts about the PS4 in front of you.');
  if (!status) h += '<p class="empty dots">Asking the console</p>';
  else {
    h += '<div style="margin-top:8px">' + leader('Address', status.ip + ':' + status.port) + leader('Firmware', status.fw || 'unknown') + leader('Handset', 'version ' + appVersion);
    var up = Math.floor(status.up);
    h += leader('Open for', up >= 3600 ? Math.floor(up / 3600) + ' h ' + Math.floor(up % 3600 / 60) + ' min' : Math.floor(up / 60) + ' min ' + (up % 60) + ' s') + '</div>';
    if (status.total) h += '<h2 class="sub" style="color:var(--ink)">Space on /data</h2><div class="meter" style="--sec:var(--ink)"><i style="width:' + Math.round((1 - status.free / status.total) * 1000) / 10 + '%"></i></div><div class="leader"><span class="k">' + size(status.free) + ' free</span><span class="dot"></span><span class="v s">of ' + size(status.total) + '</span></div>';
    h += '<h2 class="sub" style="color:var(--ink)">Phones here</h2>';
    (status.phones || []).forEach(function (p) { h += leader((p.live ? '■ ' : '□ ') + p.name, p.ip, true); });
  }
  h += '<h2 class="sub" style="color:var(--ink)">Stop press</h2>';
  var ev = (state.events || []).slice().reverse();
  if (!ev.length) h += '<p class="empty" style="padding:4px 0">Nothing yet.</p>';
  ev.forEach(function (e) { h += '<div class="leader" style="align-items:baseline;padding:6px 0"><span class="small" style="min-width:48px">' + hm(e.t) + '</span><span class="k" style="flex:1">' + esc(e.s) + '</span></div>'; });
  h += copySection();
  h += '<h2 class="sub" style="color:var(--ink)">Access</h2><div class="btns"><button class="btn ink" data-go="newkey">New code</button><button class="btn alt" data-go="signout">Sign out</button></div>';
  h += '<p class="note" style="margin-top:10px">A new code appears on the TV and locks every other phone out, in case someone else joined.</p>';
  h += '<p class="colophon">Handset ' + esc(appVersion) + '. Set in League Gothic and Newsreader. The same printed guide on the TV and in your hand.</p>';
  el.innerHTML = h;
}

// ---------------------------------------------------------------- the copy of the library kept by the phone app
// Only inside the Handset app (Android or iPhone). The app keeps library.json (titles, versions, patch, add-ons) and one picture per
// title; its shelf page shows them with the PS4 off. Pressing Refresh copy, or the first sign-in, brings them up to date.
var NAT = window.HandsetNative;
var copy = {busy: false, n: 0, of: 0, err: '', info: null, stale: false, checked: false};
function nat(m, a) { return NAT.call(m, a || {}); }
function b64(buf) { var s = '', u = new Uint8Array(buf); for (var i = 0; i < u.length; i += 0x8000) s += String.fromCharCode.apply(null, u.subarray(i, i + 0x8000)); return btoa(s); }
function readCopy() { return nat('store.get', {name: 'library.json'}).then(function (t) { try { return t ? JSON.parse(t) : null; } catch (e) { return null; } }); }
function copyUi() { if (page === 500) renderConsole(); if (page === 200) renderGames(); }
function checkCopy() {
  if (!NAT || copy.busy) return Promise.resolve();
  return Promise.all([readCopy(), api('/api/library')]).then(function (r) {
    var mine = r[0], now = r[1];
    copy.info = mine ? {copied: mine.copied, count: mine.games.filter(function (g) { return !g.gone; }).length, gone: mine.games.filter(function (g) { return g.gone; }).length} : null;
    copy.stale = !mine || mine.rev !== now.rev;
    copy.checked = true; copyUi();
  }, function () {});
}
function copyLibrary() {
  if (!NAT || copy.busy) return Promise.resolve();
  copy.busy = true; copy.err = ''; copy.n = 0; copy.of = 0; copyUi();
  var lib = null;
  return readCopy().then(function (prev) {
    return api('/api/library', {fresh: 1}).then(function (j) {
      lib = j;
      var old = {}, todo = [], now = Date.now();
      ((prev && prev.games) || []).forEach(function (g) { old[g.id] = g; });
      var games = j.games.map(function (g) {
        var o = old[g.id], x = {id: g.id, name: g.name, cat: g.cat, appVer: g.appVer, ver: g.ver, sysVer: g.sysVer, size: g.size, patch: g.patch, patchSize: g.patchSize, dlc: g.dlc, seen: now,
                                ic: !!(o && o.ic && o.appVer === g.appVer)};   // a title that changed version gets its picture again
        if (!x.ic) todo.push(x);
        return x;
      });
      var here = {};
      j.games.forEach(function (g) { here[g.id] = 1; });
      ((prev && prev.games) || []).forEach(function (o) { if (!here[o.id]) { o.gone = true; games.push(o); } });   // gone from the console, kept on the shelf
      copy.of = todo.length; copyUi();
      var i = 0;
      function worker() {
        if (i >= todo.length) return Promise.resolve();
        var x = todo[i++];
        return apiBin('/api/pic', {game: x.id}).then(function (buf) { return nat('store.putBin', {name: 'ic-' + x.id, b64: b64(buf)}).then(function () { x.ic = true; }); }, function () {})
          .then(function () { copy.n++; if (copy.n % 4 === 0) copyUi(); return worker(); });
      }
      return Promise.all([worker(), worker()]).then(function () { return games; });
    });
  }).then(function (games) {
    var out = {copied: Date.now(), rev: lib.rev, console: lib.console, games: games};
    return nat('store.put', {name: 'library.json', text: JSON.stringify(out)}).then(function () {
      copy.info = {copied: out.copied, count: games.filter(function (g) { return !g.gone; }).length, gone: games.filter(function (g) { return g.gone; }).length};
      copy.stale = false; copy.checked = true;
      flash('Copy refreshed: ' + plural(copy.info.count, 'title') + ' on this phone.');
    });
  }).catch(function (e) { copy.err = e && e.message ? e.message : 'Could not make the copy.'; flash(copy.err, true); })
    .then(function () { copy.busy = false; copyUi(); });
}
function autoCopy() {
  if (!NAT) return;
  readCopy().then(function (mine) { if (!mine) { flash('Keeping a copy of your games on this phone.'); copyLibrary(); } }, function () {});
}
function copyBanner() {
  if (!NAT || !copy.checked || !copy.stale || copy.busy) return '';
  return '<div class="press"><h2>' + (copy.info ? 'Your copy is behind' : 'No copy on this phone yet') + '</h2><p>' + (copy.info ? 'Games, versions or DLC changed on the PS4 since this phone last copied them.' : 'Copy your games to this phone and the shelf shows them with the PS4 off.') + '</p><div class="btns"><button class="btn red" data-go="cprefresh">Refresh copy</button></div></div>';
}
function copySection() {
  if (!NAT) return '';
  var h = '<h2 class="sub" style="color:var(--ink)">Copy on this phone</h2>';
  if (copy.busy) h += '<p class="note dots">Copying' + (copy.of ? ' ' + Math.min(copy.n, copy.of) + ' of ' + copy.of + ' pictures' : '') + '</p>';
  else {
    if (copy.info) h += leader('Copied', when(copy.info.copied / 1000)) + leader('Titles', String(copy.info.count)) + (copy.info.gone ? leader('No longer on the PS4', String(copy.info.gone)) : '');
    else h += '<p class="note">Nothing copied yet.</p>';
    if (copy.err) h += '<p class="err">' + esc(copy.err) + '</p>';
    h += '<div class="btns"><button class="btn ink" data-go="cprefresh">Refresh copy</button><button class="btn alt" data-go="shelf">Open the shelf</button></div>';
    h += '<p class="note" style="margin-top:10px">The shelf shows your games, with their versions and DLC, when the PS4 is off. Refresh the copy whenever you install something.</p>';
  }
  return h;
}

// ---------------------------------------------------------------- router
function render() {
  pg.className = '';
  if (!KEY) { pg.innerHTML = signInPage(); fitFlag(); paintCode(); return; }
  switch (page) {
    case 100: pg.innerHTML = frontPage(); fitFlag(); break;
    case 200: pg.innerHTML = gamesPage(); renderGames(); loadGames(); checkCopy(); break;
    case 300: pg.innerHTML = filesPage(); break;
    case 310: pg.innerHTML = sendPage(); renderSend(); loadRoots(); break;
    case 320: pg.innerHTML = capsPage(); renderCaps(); loadCaps(); break;
    case 330: pg.innerHTML = browsePage(); loadDir(browsePath); break;
    case 400: pg.innerHTML = notesPage(); renderNotes(); loadNotes(); break;
    case 500: pg.innerHTML = consolePage(); renderConsole(); loadStatus(); checkCopy(); break;
  }
}

function act(a) {
  var i = a.indexOf(':'), verb = i < 0 ? a : a.slice(0, i), arg = i < 0 ? '' : a.slice(i + 1);
  switch (verb) {
    case 'signin': { var v = ($('code').value || '').replace(/\D/g, ''); if (v.length !== 6) { authFail = 'The code is six figures.'; render(); return; } KEY = v; typedKey = true; authFail = ''; api('/api/hello', {tz: -new Date().getTimezoneOffset()}).then(function (j) { appVersion = j.version || appVersion; try { localStorage.setItem('hs.k', KEY); } catch (e) {} go(100); poll(); autoCopy(); }, function (e) { if (KEY) signedOut(offline ? 'Can not reach the PS4. Same Wi-Fi?' : e && /too many/.test(e.message) ? 'Too many wrong codes. Wait a minute, then try again.' : 'That code is wrong.'); }); return; }
    case 'pick': gSel = gSel === arg ? '' : arg; gLaunch = null; renderGames(); keepInView('.ask'); return;
    case 'unpick': gSel = ''; renderGames(); return;
    case 'launch': {
      var g = (games || []).filter(function (x) { return x.id === arg; })[0];
      gLaunch = {name: g ? g.name : arg, state: 'sent'}; gSel = ''; renderGames(); window.scrollTo(0, 0);
      api('/api/launch', {}, {id: arg}).then(function () {}, function (e) { gLaunch = {name: g ? g.name : arg, state: 'fail', err: e.message}; renderGames(); });
      return;
    }
    case 'dest': destId = arg; renderSend(); return;
    case 'choose': pick.value = ''; pick.click(); return;
    case 'retry': uploads.forEach(function (u) { if (u.id === +arg) { u.state = 'queued'; u.err = ''; } }); renderUploads(); pump(); return;
    case 'drop':
      uploads.forEach(function (u) { if (u.id === +arg) api('/api/put/drop', {d: u.dest, n: u.name, t: u.size}, {}).then(null, function () {}); });
      uploads = uploads.filter(function (u) { return u.id !== +arg; }); renderUploads(); return;
    case 'install': api('/api/install', {p: arg}, {}).then(function () { flash('Installing. Watch the PS4 for the progress.'); }, function (e) { flash('Install failed: ' + e.message, true); }); return;
    case 'kind': capKind = arg; loadCaps(); renderCaps(); return;
    case 'dir': if (page !== 330) go(330); loadDir(arg); return;
    case 'sel': browseSel = browseSel === arg ? '' : arg; browseDel = ''; renderBrowse(); keepInView('.acts-row'); return;
    case 'save': location.href = urlFor('/api/get', {p: arg, dl: 1}); return;
    case 'del': browseDel = arg; renderBrowse(); keepInView('.acts-row'); return;
    case 'delno': browseDel = ''; renderBrowse(); return;
    case 'delyes': browseDel = ''; api('/api/delete', {p: arg}, {}).then(function () { flash('Deleted.'); loadDir(browsePath); }, function (e) { flash(e.message, true); renderBrowse(); }); return;
    case 'note': { var ta = $('draft'), t = (ta.value || '').trim(); if (!t) { noteMsg = 'Write something first.'; renderNotes(); return; } api('/api/note', {}, {text: t}).then(function () { draft = ''; ta.value = ''; noteMsg = 'Sent. It is on the TV now.'; loadNotes(); }, function (e) { noteMsg = e.message; renderNotes(); }); return; }
    case 'clear': draft = ''; var d2 = $('draft'); if (d2) d2.value = ''; noteMsg = ''; renderNotes(); return;
    case 'copy': { var n = (notes || []).filter(function (x) { return x.id === +arg; })[0]; if (n) { noteMsg = copyText(n.text) ? 'Copied to your clipboard.' : 'Press and hold the text to copy it.'; renderNotes(); } return; }
    case 'delnote': api('/api/note/delete', {id: arg}, {}).then(loadNotes, function () {}); return;
    case 'newkey': api('/api/newkey', {}, {}).then(function (j) { KEY = j.key; try { localStorage.setItem('hs.k', KEY); } catch (e) {} flash('The new code is on the TV. Other phones are out.'); loadStatus(); }, function (e) { flash(e.message, true); }); return;
    case 'signout': signedOut(''); return;
    case 'cprefresh': copyLibrary(); return;
    case 'shelf': if (NAT) nat('nav.shelf').then(null, function (e) { flash(e.message, true); }); return;
  }
  if (/^\d+$/.test(a)) { if (a === '330') browsePath = ''; go(a); }
}
function keepInView(sel) { var el = document.querySelector(sel); if (el && el.scrollIntoView) el.scrollIntoView({block: 'nearest', behavior: 'smooth'}); }
var slipTimer = null;
function flash(msg, bad) {
  slip.textContent = msg; slip.className = bad ? 'bad' : ''; slip.hidden = false;
  clearTimeout(slipTimer);
  slipTimer = setTimeout(function () { slip.hidden = true; }, 3800);
}

document.addEventListener('click', function (e) {
  var t = e.target.closest ? e.target.closest('[data-go]') : null;
  if (t) act(t.getAttribute('data-go'));
});
pick.addEventListener('change', function () { if (pick.files && pick.files.length) addFiles(pick.files); });
pg.addEventListener('input', function (e) {
  if (e.target.id === 'gFind') { gFilter = e.target.value; renderGames(); }
  if (e.target.id === 'draft') draft = e.target.value;
  if (e.target.id === 'code') { e.target.value = e.target.value.replace(/\D/g, '').slice(0, 6); paintCode(); if (e.target.value.length === 6) act('signin'); }
});
pg.addEventListener('focusin', function (e) { if (e.target.id === 'code') paintCode(); });
pg.addEventListener('focusout', function (e) { if (e.target.id === 'code') paintCode(); });
pg.addEventListener('keydown', function (e) { if (e.key === 'Enter' && e.target.id === 'code') act('signin'); });
window.addEventListener('resize', fitFlag);
if (document.fonts && document.fonts.ready) document.fonts.ready.then(fitFlag);

// ---------------------------------------------------------------- polling
var polling = false;
function poll() {
  if (!KEY || document.hidden || polling) return;
  polling = true;
  var over = function () { polling = false; };
  api('/api/state').then(function (s) {
    var changed = s.rev !== state.rev;
    s.version = appVersion; state = s;
    drawTabs();
    if (changed) {
      if (page === 100) pg.innerHTML = frontPage(), fitFlag();
      if (page === 300) render();
      if (page === 400) loadNotes();
      if (page === 500) renderConsole();
    }
    if (page === 310) renderUploads();
  }, function () {}).then(over, over);
}
setInterval(poll, 1500);
setInterval(function () { if (!document.hidden) drawMast(); }, 30000);
document.addEventListener('visibilitychange', function () { if (!document.hidden) { poll(); drawMast(); } });

// ---------------------------------------------------------------- go
window.addEventListener('hashchange', function () {   // a QR scan or a pasted link while the page is already open
  if (!/^#?\d{6}$/.test(location.hash || '')) return;
  loadKey(); authFail = '';
  api('/api/hello', {tz: -new Date().getTimezoneOffset()}).then(function () { go(100); poll(); }, function () { signedOut('That code is wrong.'); });
});
if (NAT) { var sb = document.createElement('button'); sb.className = 'sigbtn'; sb.setAttribute('data-go', 'shelf'); sb.textContent = 'Open the shelf'; sig.appendChild(sb); }
loadKey();
drawMast(); drawTabs();
if (KEY) document.body.setAttribute('data-sec', 'front');
if (KEY) {
  api('/api/hello', {tz: -new Date().getTimezoneOffset()}).then(function (j) { appVersion = j.version || appVersion; state.version = appVersion; render(); poll(); autoCopy(); }, function () { render(); });
}
render();
})();
