/* Handset - the phone side. Pages are numbered like a teletext service: 100 index, 200 games, 300 files, 400 notes, 500 console.
   Everything is drawn as rows of a 40-cell teletext screen (see style.css); pictures are 2x3 mosaic blocks. */
(function () {
'use strict';

// ---------------------------------------------------------------- basics
var COLS = 40;
var PAL = ['#000', '#ee1c24', '#16d63d', '#ffe812', '#1f3cf0', '#e81cd4', '#12e4e4', '#f4f4f4'];   // teletext colour numbers 0..7
var DAYS = ['Sun', 'Mon', 'Tue', 'Wed', 'Thu', 'Fri', 'Sat'];
var MONTHS = ['Jan', 'Feb', 'Mar', 'Apr', 'May', 'Jun', 'Jul', 'Aug', 'Sep', 'Oct', 'Nov', 'Dec'];
var $ = function (id) { return document.getElementById(id); };
var hd = $('hd'), pg = $('pg'), fx = $('fx'), pnum = $('pnum'), pick = $('pick');

function esc(s) { return String(s).replace(/[&<>"']/g, function (c) { return {'&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;'}[c]; }); }
function len(s) { return Array.from(String(s)).length; }
function cut(s, n) { var a = Array.from(String(s)); return a.length <= n ? a.join('') : a.slice(0, Math.max(0, n - 1)).join('') + '…'; }
function pad(s, n) { s = String(s); var l = len(s); return l >= n ? s : s + new Array(n - l + 1).join(' '); }
function padl(s, n) { s = String(s); var l = len(s); return l >= n ? s : new Array(n - l + 1).join(' ') + s; }
function span(c, s) { return '<span class="f-' + c + '">' + esc(s) + '</span>'; }
function two(n) { return (n < 10 ? '0' : '') + n; }
function size(n) { var u = ['B', 'KB', 'MB', 'GB', 'TB'], i = 0; while (n >= 1024 && i < 4) { n /= 1024; i++; } return i === 0 ? n + ' B' : (n >= 100 ? n.toFixed(0) : n.toFixed(1)) + ' ' + u[i]; }
function when(ts) { var d = new Date(ts * 1000); return d.getDate() + ' ' + MONTHS[d.getMonth()] + ' ' + two(d.getHours()) + ':' + two(d.getMinutes()); }
function hm(ts) { var d = new Date(ts * 1000); return two(d.getHours()) + ':' + two(d.getMinutes()); }

// one line of the screen. opts: fg, bg (colour letters), dbl (double height), go (page or action), cls
function row(html, o) {
  o = o || {};
  var cls = 'r' + (o.dbl ? ' dbl' : '') + (o.bg ? ' b-' + o.bg : '') + (o.fg ? ' f-' + o.fg : '') + (o.go ? ' go' : '') + (o.cls ? ' ' + o.cls : '');
  var attr = o.go ? ' data-go="' + esc(o.go) + '"' : '';
  var inner = o.dbl ? '<span class="dh">' + html + '</span>' : html;
  return '<div class="' + cls + '"' + attr + '>' + inner + '</div>';
}
function text(s, o) { return row(esc(s), o); }
function sp(n) { return '<div class="' + (n === 2 ? 'sp2' : 'sp') + '"></div>'; }
// a line with something at each end
function lr(left, right, o) { o = o || {}; var n = COLS - 2 - len(right); return row(' ' + esc(pad(cut(left, n), n)) + esc(right) + ' ', o); }
function band(left, right, bg, fg, dbl) { return lr(left, right || '', {bg: bg || 'b', fg: fg || 'w', dbl: dbl}); }
function wrap(s, w) {
  var out = [], words = String(s).replace(/\r/g, '').split('\n');
  words.forEach(function (line) {
    var cur = '';
    line.split(' ').forEach(function (word) {
      while (len(word) > w) { if (cur) { out.push(cur); cur = ''; } var a = Array.from(word); out.push(a.slice(0, w).join('')); word = a.slice(w).join(''); }
      if (cur && len(cur) + 1 + len(word) > w) { out.push(cur); cur = word; } else cur = cur ? cur + ' ' + word : word;
    });
    out.push(cur);
  });
  return out;
}
// a big button: double-height bar with centred text
function button(label, go, bg, fg) { return row(esc(' ' + pad(label, COLS - 2) + ' '), {dbl: true, bg: bg || 'g', fg: fg || 'k', go: go}); }
function buttons(items) {   // several buttons side by side in one double-height row; items: [label, go, bg, fg]
  var w = Math.floor(COLS / items.length), h = '';
  items.forEach(function (it, i) {
    var cell = pad(' ' + it[0], w), last = i === items.length - 1;
    if (last) cell = pad(' ' + it[0], COLS - w * i);
    h += '<span class="go b-' + (it[2] || 'g') + ' f-' + (it[3] || 'k') + '" data-go="' + esc(it[1]) + '" style="display:inline-block;white-space:pre">' + esc(cell) + '</span>';
  });
  return '<div class="r dbl"><span class="dh">' + h + '</span></div>';
}

// ---------------------------------------------------------------- mosaics
// Cells come from the console as three characters each: pattern (6 bits: top-left, top-right, mid-left, mid-right, bottom-left, bottom-right), foreground, background.
function drawCells(cv, str, cols, rows) {
  var emPx = parseFloat(getComputedStyle(document.body).fontSize), dpr = window.devicePixelRatio || 1;
  var cw = emPx * 0.6 * dpr, ch = emPx * dpr;
  cv.width = Math.round(cols * cw); cv.height = Math.round(rows * ch);
  cv.style.width = (cols * 0.6) + 'em'; cv.style.height = rows + 'em';
  var x = cv.getContext('2d');
  x.fillStyle = '#000'; x.fillRect(0, 0, cv.width, cv.height);
  var sw = cw / 2, sh = ch / 3;
  for (var i = 0; i < cols * rows; i++) {
    var pat = str.charCodeAt(i * 3) - 48, fg = str.charCodeAt(i * 3 + 1) - 48, bg = str.charCodeAt(i * 3 + 2) - 48;
    var cx = i % cols, cy = Math.floor(i / cols);
    for (var k = 0; k < 6; k++) {
      var sx = cx * 2 + (k & 1), sy = cy * 3 + (k >> 1);
      var x0 = Math.round(sx * sw), x1 = Math.round((sx + 1) * sw), y0 = Math.round(sy * sh), y1 = Math.round((sy + 1) * sh);
      x.fillStyle = PAL[(pat >> k) & 1 ? fg : bg];
      x.fillRect(x0, y0, x1 - x0, y1 - y0);
    }
  }
}
function pic(str, cols, rows) { return '<canvas class="pic" data-cells="' + esc(str) + '" data-cols="' + cols + '" data-rows="' + rows + '"></canvas>'; }
function paintPics(root) {
  Array.prototype.forEach.call((root || document).querySelectorAll('canvas[data-cells]'), function (cv) {
    if (cv.dataset.done) return;
    cv.dataset.done = '1';
    drawCells(cv, cv.dataset.cells, +cv.dataset.cols, +cv.dataset.rows);
  });
}
// Hand-drawn block letters for the logo: 3 x 5 pixels per letter, each pixel 2 x 2 blocks.
var LOGO = {
  H: ['101', '101', '111', '101', '101'], A: ['010', '101', '111', '101', '101'], N: ['101', '111', '111', '111', '101'],
  D: ['110', '101', '101', '101', '110'], S: ['011', '100', '010', '001', '110'], E: ['111', '100', '110', '100', '111'], T: ['111', '010', '010', '010', '010']
};
function logo(word, colours) {
  var cols = word.length * 4 + 0, rows = 4, cells = '';
  var sixW = cols * 2, sixH = rows * 3, grid = [];
  for (var y = 0; y < sixH; y++) { grid.push(new Array(sixW).fill(0)); }
  for (var i = 0; i < word.length; i++) {
    var g = LOGO[word[i]];
    for (var py = 0; py < 5; py++) for (var px = 0; px < 3; px++) if (g[py][px] === '1')
      for (var dy = 0; dy < 2; dy++) for (var dx = 0; dx < 2; dx++) grid[1 + py * 2 + dy][i * 8 + px * 2 + dx] = colours[i];
  }
  for (var cy = 0; cy < rows; cy++) for (var cx = 0; cx < cols; cx++) {
    var pat = 0, fg = 7;
    for (var k = 0; k < 6; k++) { var v = grid[cy * 3 + (k >> 1)][cx * 2 + (k & 1)]; if (v) { pat |= 1 << k; fg = v; } }
    cells += String.fromCharCode(48 + pat, 48 + fg, 48);
  }
  return {cells: cells, cols: cols, rows: rows};
}

// ---------------------------------------------------------------- talking to the console
var appVersion = '1.00', KEY = '', offline = false, authFail = '', state = {rev: 0, events: [], transfers: [], phones: 0, launching: ''};
function loadKey() {
  var m = /^#?(\d{6})$/.exec(location.hash || '');
  if (m) { KEY = m[1]; try { localStorage.setItem('hs.k', KEY); } catch (e) {} history.replaceState(null, '', location.pathname); }
  else { try { KEY = localStorage.getItem('hs.k') || ''; } catch (e) {} }
}
function urlFor(path, params) {
  var q = [];
  for (var k in (params || {})) q.push(encodeURIComponent(k) + '=' + encodeURIComponent(params[k]));
  q.push('k=' + KEY);
  return path + '?' + q.join('&');
}
function api(path, params, body) {
  var o = {cache: 'no-store'};
  if (body !== undefined) { o.method = 'POST'; o.body = typeof body === 'string' ? body : JSON.stringify(body); o.headers = {'Content-Type': 'application/json'}; }
  return fetch(urlFor(path, params), o).then(function (r) {
    return r.json().catch(function () { return {ok: false, err: 'bad answer (' + r.status + ')'}; }).then(function (j) {
      offline = false;
      if (r.status === 401) { signedOut('wrong code'); throw new Error('wrong code'); }
      if (!j.ok) throw new Error(j.err || ('error ' + r.status));
      return j;
    });
  }, function (e) { offline = true; drawHeader(); throw e; });
}

// ---------------------------------------------------------------- header, fast keys, paging
var PAGES = {100: 'HOME', 200: 'GAMES', 300: 'FILES', 310: 'SEND', 320: 'CAPTURES', 330: 'BROWSE', 400: 'NOTES', 500: 'CONSOLE'};
var page = 100, hdAnim = null, typed = '';
function drawHeader() {
  var d = new Date();
  var shown = 'P' + page;
  if (typed) shown = 'P' + (typed + '--').slice(0, 3);
  else if (hdAnim) shown = 'P' + hdAnim.n;
  var logoLetters = 'HANDSET', cols = ['r', 'g', 'y', 'c', 'm', 'g', 'w'], h = '<span class="pn f-w">' + esc(pad(shown, 5)) + '</span>';
  for (var i = 0; i < 7; i++) h += span(cols[i], logoLetters[i]);
  h += span('w', ' ' + page);
  var right = offline ? 'NO SIGNAL' : DAYS[d.getDay()] + ' ' + two(d.getDate()) + ' ' + MONTHS[d.getMonth()] + ' ' + two(d.getHours()) + ':' + two(d.getMinutes()) + '/' + two(d.getSeconds());
  var left = 5 + 7 + 1 + String(page).length;
  var gap = COLS - left - len(right);
  h += esc(new Array(Math.max(1, gap) + 1).join(' '));
  if (offline) h += '<span class="f-r flash">' + esc(right) + '</span>';
  else h += span('w', right.slice(0, right.length - 8)) + span('y', right.slice(right.length - 8));
  hd.innerHTML = h;
}
function drawFast() {
  var items = [['r', 'HOME', 100], ['g', 'GAMES', 200], ['y', 'FILES', 300], ['c', 'NOTES', 400]];
  var h = '';
  items.forEach(function (it) {
    var cur = page === it[2] || (it[2] === 300 && page >= 300 && page < 400) || (it[2] === 100 && page === 500);
    h += '<a class="f-' + it[0] + (cur ? ' cur' : '') + '" href="#" data-go="' + it[2] + '">' + esc(it[1]) + '</a>';
  });
  fx.innerHTML = h;
}
function hunt(from, to) {   // a set looking for its page
  var steps = 8, i = 0;
  if (hdAnim && hdAnim.t) clearInterval(hdAnim.t);
  hdAnim = {n: from, t: setInterval(function () {
    i++;
    if (i >= steps) { clearInterval(hdAnim.t); hdAnim = null; } else hdAnim.n = Math.round(from + (to - from) * i / steps);
    drawHeader();
  }, 45)};
}
function go(p) {
  p = +p;
  if (!PAGES[p] && p !== 100) return;
  if (!KEY && p !== 100) p = 100;
  var from = page;
  page = p; typed = '';
  if (from !== p) hunt(from, p);
  drawHeader(); drawFast();
  window.scrollTo(0, 0);
  render();
}

// ---------------------------------------------------------------- sign in
function signedOut(msg) {
  KEY = ''; authFail = msg || '';
  try { localStorage.removeItem('hs.k'); } catch (e) {}
  page = 100; render(); drawFast(); drawHeader();
}
function signInPage() {
  var h = row(esc(' HANDSET'), {dbl: true, bg: 'b', fg: 'w'});
  h += sp();
  h += text(' Enter the code shown on the TV', {fg: 'y'});
  h += text(' (page 100 of the Handset app).', {fg: 'y'});
  h += sp();
  h += '<input id="code" class="fld big" type="text" inputmode="numeric" pattern="[0-9]*" maxlength="6" autocomplete="off" placeholder="------" style="letter-spacing:.4em">';
  h += sp();
  h += button('SIGN IN', 'signin', 'g', 'k');
  if (authFail) h += sp() + text(' ' + authFail.toUpperCase(), {fg: 'r', cls: 'flash'});
  h += sp();
  h += text(' Scanning the picture on the TV', {fg: 'c'});
  h += text(' signs you in without typing.', {fg: 'c'});
  return h;
}

// ---------------------------------------------------------------- 100 index
function indexPage() {
  var L = logo('HANDSET', [1, 2, 3, 6, 5, 2, 7]);
  var h = sp();
  h += '<div style="width:24em;display:flex;justify-content:center">' + pic(L.cells, L.cols, L.rows) + '</div>';
  h += sp();
  h += text(' Your phone is the remote', {fg: 'y', dbl: true});
  h += text(' for the PS4 in front of you.', {fg: 'w'});
  h += sp();
  var items = [
    [200, 'GAMES', 'Start anything that is installed'],
    [300, 'FILES', 'Send to the PS4, or fetch captures'],
    [400, 'NOTES', 'Type here, read it on the TV'],
    [500, 'CONSOLE', 'Space left, phones, new code']
  ];
  items.forEach(function (it) {
    var dots = new Array(Math.max(2, COLS - 2 - it[1].length - 3 - 1)).join('.');
    h += row(' ' + span('w', it[1] + ' ') + span('c', dots) + span('y', ' ' + it[0]), {dbl: true, go: String(it[0])});
    h += row(' ' + span('c', it[2]), {go: String(it[0])});
    h += sp();
  });
  var ev = state.events && state.events.length ? state.events[state.events.length - 1] : null;
  if (ev) {
    h += row(esc(' ' + pad('LATEST', COLS - 1)), {bg: 'b', fg: 'w'});
    h += row(' ' + span('c', hm(ev.t) + ' ') + span(['k', 'r', 'g', 'y', 'b', 'm', 'c', 'w'][ev.c] || 'w', cut(ev.s, COLS - 8)));
  }
  return h;
}

// ---------------------------------------------------------------- 200 games
var games = null, gamesErr = '', gFilter = '', gSel = '', gLaunch = null;
function loadGames() {
  api('/api/games').then(function (j) {
    games = j.games; gamesErr = '';
    if (page === 200) renderGames();
    if (j.pending > 0) setTimeout(function () { if (page === 200) loadGames(); }, 1500);
  }, function (e) { gamesErr = e.message; if (page === 200) renderGames(); });
}
function gamesPage() {
  var h = '<div id="gHead"></div>';
  h += '<input id="gFind" class="fld" type="text" autocomplete="off" autocapitalize="off" autocorrect="off" spellcheck="false" placeholder=" FIND A GAME" value="' + esc(gFilter) + '">';
  h += '<div id="gList"></div>';
  return h;
}
function renderGames() {
  var head = $('gHead'), list = $('gList');
  if (!head) return;
  var shown = (games || []).filter(function (g) { return !gFilter || g.name.toLowerCase().indexOf(gFilter.toLowerCase()) >= 0 || g.id.toLowerCase().indexOf(gFilter.toLowerCase()) >= 0; });
  head.innerHTML = band('GAMES', games ? shown.length + (gFilter ? ' of ' + games.length : ' on this console') : '');
  var h = '';
  if (gLaunch) {
    h += row(esc(' ' + pad(gLaunch.state === 'sent' ? 'STARTING ' + cut(gLaunch.name.toUpperCase(), 28) : gLaunch.state === 'fail' ? 'COULD NOT START IT' : '', COLS - 1)), {bg: gLaunch.state === 'fail' ? 'r' : 'y', fg: gLaunch.state === 'fail' ? 'w' : 'k', dbl: true});
    if (gLaunch.state === 'sent') { h += text(' The PS4 closes Handset while the game runs.', {fg: 'c'}); h += text(' Open Handset again from the home screen', {fg: 'c'}); h += text(' to get back here.', {fg: 'c'}); }
    if (gLaunch.state === 'fail') h += text(' ' + cut(gLaunch.err, COLS - 2), {fg: 'r'});
    h += sp();
  }
  if (!games && !gamesErr) h += text(' Looking for games...', {fg: 'c', cls: 'flash'});
  if (gamesErr) h += text(' ' + cut(gamesErr, COLS - 2), {fg: 'r'});
  if (games && !shown.length) h += text(games.length ? ' Nothing matches that.' : ' No games found. Is anything installed?', {fg: 'y'});
  shown.forEach(function (g) {
    var sel = gSel === g.id;
    var lines = wrap(g.name, 27).slice(0, 3);
    var t = '';
    lines.forEach(function (l, i) { t += row(esc(' ' + l), {fg: 'w'}); });
    t += row(' ' + span('c', g.id), {});
    var pict = g.cells ? pic(g.cells, 10, 6) : '<div style="width:6em;height:6em" class="f-c flash">...</div>';
    h += '<div class="cardrow go' + (sel ? ' sel' : '') + '" data-go="pick:' + esc(g.id) + '">' + pict + '<div class="txt">' + t + '</div></div>';
    if (sel) {
      h += row(esc(' ' + pad('START THIS ONE?', COLS - 1)), {bg: 'r', fg: 'w', dbl: true});
      h += buttons([['YES, START', 'launch:' + g.id, 'g', 'k'], ['NO', 'unpick', 'k', 'c']]);
    }
    h += sp();
  });
  list.innerHTML = h;
  paintPics(list);
}

// ---------------------------------------------------------------- 300 files menu
function filesPage() {
  var h = band('FILES', '');
  h += sp();
  [[310, 'SEND TO THE PS4', 'Pick files on this phone'], [320, 'CAPTURES', 'Screenshots and clips, onto this phone'], [330, 'BROWSE', 'Other folders and USB drives']].forEach(function (it) {
    var dots = new Array(Math.max(2, COLS - 2 - it[1].length - 3 - 1)).join('.');
    h += row(' ' + span('w', it[1] + ' ') + span('c', dots) + span('y', ' ' + it[0]), {dbl: true, go: String(it[0])});
    h += row(' ' + span('c', it[2]), {go: String(it[0])});
    h += sp();
  });
  var rcv = state.transfers.filter(function (t) { return !t.fin && !t.fail; });
  if (rcv.length) h += row(esc(' ' + pad('RECEIVING ' + rcv.length + ' FILE' + (rcv.length > 1 ? 'S' : ''), COLS - 1)), {bg: 'g', fg: 'k', go: '310', cls: 'flash'});
  return h;
}

// ---------------------------------------------------------------- 310 send
var roots = null, destId = 'inbox', uploads = [], upRunning = false, upSeq = 0;
function destRoot() { var r = (roots || []).filter(function (x) { return x.id === destId; })[0]; return r || (roots || []).filter(function (x) { return x.write; })[0]; }
function loadRoots() {
  api('/api/roots').then(function (j) { roots = j.roots; if (page === 310) renderSend(); if (page === 330) renderBrowse(); if (page === 500) renderConsole(); }, function () {});
}
function sendPage() {
  return '<div id="sHead"></div><div id="sList"></div>';
}
function renderSend() {
  var head = $('sHead'), list = $('sList');
  if (!head) return;
  var h = band('SEND TO THE PS4', '');
  h += sp();
  var r = destRoot();
  var writable = (roots || []).filter(function (x) { return x.write; });
  h += row(' ' + span('c', 'SAVE IN'), {});
  if (r) {
    h += row(esc(' ' + pad(cut(r.label, COLS - 10), COLS - 9) + ' ' + 'change '), {dbl: true, bg: 'b', fg: 'w', go: 'dest'});
    h += row(' ' + span('c', pad(cut(r.path, 24), COLS - 2 - len(size(r.free) + ' free'))) + span('w', size(r.free) + ' free'));
    if (r.free && r.total) h += '<div class="bar free"><i style="width:' + Math.round((1 - r.free / r.total) * 160) / 160 * 100 + '%"></i></div>';
  } else h += text(' ...', {fg: 'c'});
  h += sp();
  h += button('CHOOSE FILES', 'choose', 'g', 'k');
  h += text(' Keep this page open while they go.', {fg: 'y'});
  h += sp();
  head.innerHTML = h;
  renderUploads();
}
function renderUploads() {
  var list = $('sList');
  if (!list) return;
  var h = '';
  if (!uploads.length) {
    h += text(' Nothing sent yet.', {fg: 'w'});
    h += text(' Pick a .pkg and you can install it', {fg: 'c'});
    h += text(' from here once it has arrived.', {fg: 'c'});
  }
  uploads.slice().reverse().forEach(function (u) {
    var frac = u.size ? u.sent / u.size : 1, bad = u.state === 'fail';
    h += row(' ' + span(bad ? 'r' : 'w', cut(u.name, COLS - 2)));
    h += '<div class="bar' + (bad ? ' bad' : '') + '"><i style="width:' + Math.round(frac * 80) / 80 * 100 + '%"></i></div>';
    var left = u.state === 'queued' ? 'waiting' : u.state === 'sending' ? Math.floor(frac * 100) + '%  ' + size(u.sent) + ' of ' + size(u.size) : u.state === 'done' ? 'RECEIVED  ' + size(u.size) : 'FAILED';
    var right = u.state === 'sending' && u.speed ? size(u.speed) + '/s' : '';
    h += row(' ' + span(u.state === 'done' ? 'g' : bad ? 'r' : 'c', pad(cut(left, COLS - 2 - len(right)), COLS - 2 - len(right))) + span('c', right));
    if (bad) h += text(' ' + cut(u.err, COLS - 2), {fg: 'r'});
    if (bad) h += buttons([['TRY AGAIN', 'retry:' + u.id, 'y', 'k'], ['DROP IT', 'drop:' + u.id, 'r', 'w']]);
    if (u.state === 'done' && /\.pkg$/i.test(u.name)) h += buttons([['INSTALL ON THE PS4', 'install:' + u.path, 'y', 'k']]);
    h += sp();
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
    if (off >= u.size && u.size > 0) return Promise.resolve();
    var end = Math.min(u.size, off + CHUNK);
    return xhrChunk(u, off, end).then(function (r) {
      if (r.status === 200) { off = end; u.sent = off; fails = 0; if (u.size === 0) return; return step(); }
      var msg = (r.j && r.j.err) || ('error ' + r.status);
      if (r.status === 409 || r.status >= 500 && r.status !== 507) return resync(msg);
      throw new Error(msg);
    }, function (e) { return resync(e.message); });
  }
  function resync(msg) {
    if (++fails > 6) throw new Error(msg);
    return sleep(800 * fails).then(function () { return api('/api/put/status', {d: u.dest, n: u.name}); }).then(function (st) {
      off = Math.min(st.have, u.size); if (off > (u.sent || 0) + CHUNK) off = u.sent || 0; u.sent = off; return step();
    }, function () { return resync(msg); });
  }
  return step().then(function () { u.state = 'done'; u.sent = u.size; u.path = u.dest.replace(/\/$/, '') + '/' + u.name; }, function (e) { u.state = 'fail'; u.err = e.message; });
}
function pump() {
  if (upRunning) return;
  var next = uploads.filter(function (u) { return u.state === 'queued'; })[0];
  if (!next) return;
  upRunning = true;
  sendOne(next).then(function () { upRunning = false; renderUploads(); pump(); });
}
function addFiles(files) {
  var r = destRoot();
  if (!r) return;
  Array.prototype.forEach.call(files, function (f) {
    uploads.push({id: ++upSeq, file: f, name: f.name, size: f.size, dest: r.path, destLabel: r.label, sent: 0, state: 'queued', err: '', samples: [], speed: 0, path: ''});
  });
  renderUploads(); pump();
}

// ---------------------------------------------------------------- 320 captures
var capKind = 'photo', caps = null, capErr = '';
function loadCaps() {
  caps = null; capErr = '';
  api('/api/captures', {kind: capKind}).then(function (j) { caps = j.items; if (page === 320) renderCaps(); }, function (e) { capErr = e.message; if (page === 320) renderCaps(); });
}
function capsPage() { return '<div id="cHead"></div><div id="cList"></div>'; }
var thumbObserver = null;
function renderCaps() {
  var head = $('cHead'), list = $('cList');
  if (!head) return;
  head.innerHTML = band('CAPTURES', caps ? caps.length + ' newest' : '') + buttons([['PICTURES', 'kind:photo', capKind === 'photo' ? 'y' : 'k', capKind === 'photo' ? 'k' : 'y'], ['CLIPS', 'kind:video', capKind === 'video' ? 'y' : 'k', capKind === 'video' ? 'k' : 'y']]) + sp();
  var h = '';
  if (!caps && !capErr) h += text(' Looking...', {fg: 'c', cls: 'flash'});
  if (capErr) h += text(' ' + cut(capErr, 38), {fg: 'r'});
  if (caps && !caps.length) { h += text(' Nothing here yet.', {fg: 'w'}); h += text(' Take a screenshot with the SHARE button.', {fg: 'c'}); }
  (caps || []).forEach(function (c, i) {
    var pict = c.v ? '<div style="width:8.4em;height:5em;background:#1f3cf0;position:relative" class="f-w"><div class="r" style="position:absolute;top:2em">' + esc('   ▶  CLIP') + '</div></div>'
                   : '<canvas class="pic" data-thumb="' + esc(c.p) + '" data-cols="14" data-rows="5" style="width:8.4em;height:5em;background:#1f3cf0"></canvas>';
    var t = row(' ' + span('w', cut(c.n.replace(/\.[^.]+$/, ''), 24)));
    t += row(' ' + span('c', when(c.t)));
    t += row(' ' + span('c', size(c.s)));
    t += '<div class="r dbl"><span class="dh">' + '<a class="go b-g f-k" style="display:inline-block;white-space:pre" href="' + esc(urlFor('/api/get', {p: c.p, dl: 1})) + '" download>' + esc(' SAVE ') + '</a>' + esc(' ') + '<a class="go b-c f-k" style="display:inline-block;white-space:pre" href="' + esc(urlFor('/api/get', {p: c.p})) + '" target="_blank">' + esc(' VIEW ') + '</a></span></div>';
    h += '<div class="cardrow">' + pict + '<div class="txt">' + t + '</div></div>' + sp();
  });
  list.innerHTML = h;
  // thumbnails are made by the console one at a time, so ask for them as they scroll into view
  var cvs = list.querySelectorAll('canvas[data-thumb]');
  if ('IntersectionObserver' in window) {
    if (thumbObserver) thumbObserver.disconnect();
    thumbObserver = new IntersectionObserver(function (es) { es.forEach(function (e) { if (e.isIntersecting) { thumbObserver.unobserve(e.target); fetchThumb(e.target); } }); }, {rootMargin: '200px'});
    Array.prototype.forEach.call(cvs, function (cv) { thumbObserver.observe(cv); });
  } else Array.prototype.forEach.call(cvs, fetchThumb);
}
var thumbQueue = [], thumbBusy = 0;
function fetchThumb(cv) { thumbQueue.push(cv); thumbPump(); }
function thumbPump() {
  if (thumbBusy >= 2 || !thumbQueue.length) return;
  var cv = thumbQueue.shift();
  if (!document.body.contains(cv)) return thumbPump();
  thumbBusy++;
  api('/api/thumb', {p: cv.dataset.thumb}).then(function (j) { drawCells(cv, j.cells, 14, 5); }, function () {}).then(function () { thumbBusy--; thumbPump(); });
}

// ---------------------------------------------------------------- 330 browse
var browsePath = '', browseSel = '', browseDel = '', browseItems = null, browseErr = '';
function loadDir(p) {
  browsePath = p; browseSel = ''; browseDel = ''; browseItems = null; browseErr = '';
  renderBrowse();
  if (!p) { loadRoots(); return; }
  api('/api/ls', {d: p}).then(function (j) { browseItems = j.items; if (page === 330) renderBrowse(); }, function (e) { browseErr = e.message; if (page === 330) renderBrowse(); });
}
function browsePage() { return '<div id="bBody"></div>'; }
function deletable(p) { return p.indexOf('/data/handset/inbox/') === 0 || p.indexOf('/data/pkg/') === 0; }
function renderBrowse() {
  var el = $('bBody');
  if (!el) return;
  var h = '';
  if (!browsePath) {
    h += band('BROWSE', 'folders');
    h += sp();
    if (!roots) h += text(' ...', {fg: 'c', cls: 'flash'});
    (roots || []).forEach(function (r) {
      h += row(' ' + span('w', pad(cut(r.label, 24), COLS - 2 - len(r.write ? size(r.free) + ' free' : 'read only'))) + span('c', r.write ? size(r.free) + ' free' : 'read only'), {dbl: true, go: 'dir:' + r.path});
      h += row(' ' + span('c', r.path), {go: 'dir:' + r.path});
      h += sp();
    });
  } else {
    h += band(cut(browsePath, COLS - 4), '');
    var up = browsePath.replace(/\/[^\/]+$/, '');
    var isRoot = (roots || []).some(function (r) { return r.path === browsePath; });
    h += row(' ' + span('y', '← back'), {dbl: true, go: isRoot ? 'dir:' : 'dir:' + (up || '/')});
    if (!browseItems && !browseErr) h += text(' ...', {fg: 'c', cls: 'flash'});
    if (browseErr) h += text(' ' + cut(browseErr, 38), {fg: 'r'});
    if (browseItems && !browseItems.length) h += text(' Empty.', {fg: 'w'});
    (browseItems || []).forEach(function (it) {
      var full = browsePath.replace(/\/$/, '') + '/' + it.n, sel = browseSel === full;
      if (it.d) {
        h += row(' ' + span('y', '▶ ' + cut(it.n, COLS - 4)), {go: 'dir:' + full});
      } else {
        h += row(' ' + span(/\.pkg$/i.test(it.n) ? 'g' : 'w', cut(it.n, COLS - 2)), {go: 'sel:' + full});
        h += row(' ' + span('c', size(it.s) + (it.t ? '  ' + when(it.t) : '')), {go: 'sel:' + full});
        if (sel && browseDel === full) {
          h += text(' Delete it from the PS4 for good?', {fg: 'y'});
          h += buttons([['YES, DELETE', 'delyes:' + full, 'r', 'w'], ['NO', 'delno:', 'g', 'k']]);
        } else if (sel) {
          var b = [['SAVE', 'save:' + full, 'g', 'k']];
          if (/\.pkg$/i.test(it.n)) b.push(['INSTALL', 'install:' + full, 'y', 'k']);
          if (deletable(full)) b.push(['DELETE', 'del:' + full, 'r', 'w']);
          h += buttons(b);
        }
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
  var h = band('NOTES', '');
  h += '<textarea id="draft" class="fld" placeholder=" Type something for the TV..." maxlength="4000">' + esc(draft) + '</textarea>';
  h += buttons([['SEND TO THE TV', 'note', 'g', 'k'], ['CLEAR', 'clear', 'r', 'w']]);
  h += '<div id="nMsg"></div><div id="nList"></div>';
  return h;
}
function renderNotes() {
  var list = $('nList'), msg = $('nMsg');
  if (!list) return;
  msg.innerHTML = noteMsg ? text(' ' + cut(noteMsg, 38), {fg: noteMsg.indexOf('Sent') === 0 ? 'g' : 'r'}) : '';
  var h = sp();
  if (notesErr) h += text(' ' + cut(notesErr, 38), {fg: 'r'});
  if (notes && !notes.length) {
    h += text(' Nothing yet. What you send shows up', {fg: 'c'}); h += text(' on the TV, page 400.', {fg: 'c'}); h += sp();
    h += text(' To type INTO a game, use the PlayStation', {fg: 'y'}); h += text(' App. Handset can only reach itself.', {fg: 'y'});
  }
  (notes || []).forEach(function (n) {
    h += row(esc(' ' + pad(n.phone ? 'YOU' : 'FROM THE PS4', COLS - 7)) + '', {fg: n.phone ? 'g' : 'c'}).replace('</div>', '<span class="f-y" style="position:absolute;right:.6em">' + esc(hm(n.t)) + '</span></div>');
    wrap(n.text, COLS - 2).slice(0, 12).forEach(function (l) { h += text(' ' + l, {fg: 'w'}); });
    h += '<div class="r dbl"><span class="dh"><a class="go b-y f-k" style="display:inline-block;white-space:pre" data-go="copy:' + n.id + '"> COPY </a>' + esc(' ') + '<a class="go b-r f-w" style="display:inline-block;white-space:pre" data-go="delnote:' + n.id + '"> DELETE </a></span></div>';
    h += sp();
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
  var h = band('CONSOLE', '');
  h += sp();
  if (!status) h += text(' ...', {fg: 'c', cls: 'flash'});
  else {
    function kv(k, v, c) { return row(' ' + span('c', pad(k, 12)) + span(c || 'w', cut(v, COLS - 14))); }
    h += kv('ADDRESS', status.ip + ':' + status.port);
    h += kv('FIRMWARE', status.fw || 'unknown');
    h += kv('HANDSET', 'version ' + appVersion);
    var up = Math.floor(status.up); h += kv('OPEN FOR', up >= 3600 ? Math.floor(up / 3600) + 'h ' + Math.floor(up % 3600 / 60) + 'm' : Math.floor(up / 60) + 'm ' + (up % 60) + 's');
    if (status.total) {
      h += sp();
      h += row(' ' + span('c', pad('SPACE ON /data', COLS - 2 - len(size(status.free) + ' free'))) + span('w', size(status.free) + ' free'));
      h += '<div class="bar free"><i style="width:' + Math.round((1 - status.free / status.total) * 160) / 160 * 100 + '%"></i></div>';
    }
    h += sp();
    h += row(esc(' ' + pad('PHONES HERE', COLS - 1)), {bg: 'b', fg: 'w'});
    (status.phones || []).forEach(function (p) { h += row(' ' + span(p.live ? 'g' : 'y', p.live ? '■ ' : '□ ') + span('w', cut(p.name, 16)) + span('c', '  ' + p.ip)); });
  }
  h += sp();
  h += row(esc(' ' + pad('RECENT', COLS - 1)), {bg: 'b', fg: 'w'});
  (state.events || []).slice().reverse().forEach(function (e) { h += row(' ' + span('c', hm(e.t) + ' ') + span(['k', 'r', 'g', 'y', 'b', 'm', 'c', 'w'][e.c] || 'w', cut(e.s, COLS - 8))); });
  h += sp();
  h += buttons([['NEW CODE', 'newkey', 'y', 'k'], ['SIGN OUT', 'signout', 'r', 'w']]);
  h += text(' NEW CODE locks everyone out but this', {fg: 'c'});
  h += text(' phone, in case someone else joined.', {fg: 'c'});
  el.innerHTML = h;
}

// ---------------------------------------------------------------- router
function render() {
  if (!KEY) { pg.innerHTML = signInPage(); return; }
  switch (page) {
    case 100: pg.innerHTML = indexPage(); paintPics(pg); break;
    case 200: pg.innerHTML = gamesPage(); renderGames(); if (!games) loadGames(); else loadGames(); break;
    case 300: pg.innerHTML = filesPage(); break;
    case 310: pg.innerHTML = sendPage(); renderSend(); loadRoots(); break;
    case 320: pg.innerHTML = capsPage(); renderCaps(); loadCaps(); break;
    case 330: pg.innerHTML = browsePage(); loadDir(browsePath); break;
    case 400: pg.innerHTML = notesPage(); renderNotes(); loadNotes(); break;
    case 500: pg.innerHTML = consolePage(); renderConsole(); loadStatus(); break;
  }
}

function act(a) {
  var i = a.indexOf(':'), verb = i < 0 ? a : a.slice(0, i), arg = i < 0 ? '' : a.slice(i + 1);
  switch (verb) {
    case 'signin': { var v = ($('code').value || '').replace(/\D/g, ''); if (v.length !== 6) { authFail = 'six digits please'; render(); return; } KEY = v; authFail = ''; api('/api/hello', {tz: -new Date().getTimezoneOffset()}).then(function () { try { localStorage.setItem('hs.k', KEY); } catch (e) {} go(100); poll(); }, function () { if (KEY) { signedOut(offline ? 'cannot reach the PS4' : 'wrong code'); } }); return; }
    case 'pick': gSel = gSel === arg ? '' : arg; gLaunch = null; renderGames(); return;
    case 'unpick': gSel = ''; renderGames(); return;
    case 'launch': {
      var g = (games || []).filter(function (x) { return x.id === arg; })[0];
      gLaunch = {name: g ? g.name : arg, state: 'sent'}; gSel = ''; renderGames(); window.scrollTo(0, 0);
      api('/api/launch', {}, {id: arg}).then(function () {}, function (e) { gLaunch = {name: g ? g.name : arg, state: 'fail', err: e.message}; renderGames(); });
      return;
    }
    case 'dest': { var w = (roots || []).filter(function (x) { return x.write; }); if (!w.length) return; var idx = w.map(function (x) { return x.id; }).indexOf(destRoot().id); destId = w[(idx + 1) % w.length].id; renderSend(); return; }
    case 'choose': pick.value = ''; pick.click(); return;
    case 'retry': uploads.forEach(function (u) { if (u.id === +arg) { u.state = 'queued'; u.err = ''; } }); renderUploads(); pump(); return;
    case 'drop': uploads = uploads.filter(function (u) { return u.id !== +arg; }); renderUploads(); return;
    case 'install': api('/api/install', {p: arg}, {}).then(function () { flash('Installing: watch the PS4', 'g'); }, function (e) { flash('Install failed: ' + e.message, 'r'); }); return;
    case 'kind': capKind = arg; loadCaps(); renderCaps(); return;
    case 'dir': if (page !== 330) go(330); loadDir(arg); return;
    case 'sel': browseSel = browseSel === arg ? '' : arg; renderBrowse(); return;
    case 'save': location.href = urlFor('/api/get', {p: arg, dl: 1}); return;
    case 'del': browseDel = arg; renderBrowse(); return;
    case 'delno': browseDel = ''; renderBrowse(); return;
    case 'delyes': browseDel = ''; api('/api/delete', {p: arg}, {}).then(function () { flash('Deleted.', 'g'); loadDir(browsePath); }, function (e) { flash(e.message, 'r'); renderBrowse(); }); return;
    case 'note': { var ta = $('draft'); var t = (ta.value || '').trim(); if (!t) { noteMsg = 'Type something first'; renderNotes(); return; } api('/api/note', {}, {text: t}).then(function () { draft = ''; ta.value = ''; noteMsg = 'Sent. It is on the TV now.'; loadNotes(); }, function (e) { noteMsg = e.message; renderNotes(); }); return; }
    case 'clear': draft = ''; var d2 = $('draft'); if (d2) d2.value = ''; noteMsg = ''; renderNotes(); return;
    case 'copy': { var n = (notes || []).filter(function (x) { return x.id === +arg; })[0]; if (n) { noteMsg = copyText(n.text) ? 'Sent to your clipboard' : 'Press and hold the text to copy it'; renderNotes(); } return; }
    case 'delnote': api('/api/note/delete', {id: arg}, {}).then(loadNotes, function () {}); return;
    case 'newkey': api('/api/newkey', {}, {}).then(function (j) { KEY = j.key; try { localStorage.setItem('hs.k', KEY); } catch (e) {} flash('New code is on the TV. Other phones are out.', 'g'); loadStatus(); }, function (e) { flash(e.message, 'r'); }); return;
    case 'signout': signedOut(''); return;
  }
  if (/^\d+$/.test(a)) {
    if (a === '310' || a === '320' || a === '330') { if (a === '330') browsePath = ''; }
    go(a);
  }
}
var flashTimer = null;
function flash(msg, c) {
  var el = $('toast');
  if (!el) { el = document.createElement('div'); el.id = 'toast'; el.className = 'r'; el.style.cssText = 'position:fixed;left:0;right:0;bottom:calc(2em + env(safe-area-inset-bottom));width:24em;max-width:100vw;margin:0 auto;z-index:9;height:auto;white-space:pre-wrap'; document.body.appendChild(el); }
  var lines = wrap(msg, COLS - 2);
  el.innerHTML = lines.map(function (l) { return '<div class="r b-' + (c === 'r' ? 'r' : 'g') + ' f-' + (c === 'r' ? 'w' : 'k') + '">' + esc(' ' + pad(l, COLS - 1)) + '</div>'; }).join('');
  el.style.display = 'block';
  clearTimeout(flashTimer);
  flashTimer = setTimeout(function () { el.style.display = 'none'; }, 3500);
}

document.addEventListener('click', function (e) {
  var t = e.target.closest ? e.target.closest('[data-go]') : null;
  if (t) {
    if (t.tagName === 'A' && t.getAttribute('href') === '#') e.preventDefault();
    act(t.getAttribute('data-go'));
  }
  if (e.target.closest && e.target.closest('#hd .pn')) { pnum.value = ''; pnum.focus(); }
});
pick.addEventListener('change', function () { if (pick.files && pick.files.length) addFiles(pick.files); });
pg.addEventListener('input', function (e) {
  if (e.target.id === 'gFind') { gFilter = e.target.value; renderGames(); }
  if (e.target.id === 'draft') draft = e.target.value;
});
pg.addEventListener('keydown', function (e) { if (e.key === 'Enter' && e.target.id === 'code') act('signin'); });
// typing a page number, like a remote's number keys
pnum.addEventListener('input', function () {
  typed = pnum.value.replace(/\D/g, '').slice(0, 3);
  drawHeader();
  if (typed.length === 3) {
    var n = +typed; typed = ''; pnum.value = ''; pnum.blur();
    if (PAGES[n]) go(n); else { drawHeader(); flash('No page ' + n + '. Try 100.', 'r'); }
  }
});
pnum.addEventListener('blur', function () { typed = ''; drawHeader(); });

// ---------------------------------------------------------------- polling
var polling = false;
function poll() {
  if (!KEY || document.hidden) return;
  api('/api/state').then(function (s) {
    var changed = s.rev !== state.rev;
    var wasPhones = state.phones;
    s.version = appVersion; state = s;
    drawHeader();
    if (changed) {
      if (page === 100) { var el = pg; render(); }
      if (page === 300) render();
      if (page === 400) loadNotes();
      if (page === 500) renderConsole();
      if (page === 200 && s.pending > 0) loadGames();
    }
    if (page === 310) renderUploads();
    if (gLaunch && gLaunch.state === 'sent' && !s.launching && page === 200 && false) { gLaunch = null; renderGames(); }
  }, function () {});
}
setInterval(poll, 1500);
setInterval(function () { if (!document.hidden) drawHeader(); }, 1000);
document.addEventListener('visibilitychange', function () { if (!document.hidden) { poll(); drawHeader(); } });

// ---------------------------------------------------------------- go
window.addEventListener('hashchange', function () {   // a QR scan or pasted link while the page is already open
  if (!/^#?\d{6}$/.test(location.hash || '')) return;
  loadKey(); authFail = '';
  api('/api/hello', {tz: -new Date().getTimezoneOffset()}).then(function () { go(100); poll(); }, function () { signedOut('wrong code'); });
});
loadKey();
drawHeader(); drawFast();
if (KEY) {
  api('/api/hello', {tz: -new Date().getTimezoneOffset()}).then(function (j) { appVersion = j.version; state.version = j.version; render(); poll(); }, function () { render(); });
}
render();
})();
