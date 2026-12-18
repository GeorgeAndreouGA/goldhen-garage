/* Handset app, the shelf. Opens first inside the phone app. With the PS4 off it shows the copy of the library the app keeps:
   titles, versions, patches and DLC. When the PS4 answers, a button (or, right at launch, a jump) goes to the live Handset page.
   Everything outside the page (the copy, the console's address, looking for the PS4) goes through window.HandsetNative, see native.js. */
(function () {
'use strict';
var DAYS = ['Sun', 'Mon', 'Tue', 'Wed', 'Thu', 'Fri', 'Sat'];
var MONTHS = ['Jan', 'Feb', 'Mar', 'Apr', 'May', 'Jun', 'Jul', 'Aug', 'Sep', 'Oct', 'Nov', 'Dec'];
var $ = function (id) { return document.getElementById(id); };
var pg = $('pg'), slip = $('slip'), NAT = window.HandsetNative, T = window.HandsetTitles;
function esc(s) { return String(s).replace(/[&<>"']/g, function (c) { return {'&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;'}[c]; }); }
function two(n) { return (n < 10 ? '0' : '') + n; }
function size(n) { var u = ['B', 'KB', 'MB', 'GB', 'TB'], i = 0; while (n >= 1024 && i < 4) { n /= 1024; i++; } return i === 0 ? n + ' B' : (n >= 100 ? n.toFixed(0) : n.toFixed(1)) + ' ' + u[i]; }
function when(ms) { var d = new Date(ms); return d.getDate() + ' ' + MONTHS[d.getMonth()] + ', ' + two(d.getHours()) + ':' + two(d.getMinutes()); }
function plural(n, one, many) { return n + ' ' + (n === 1 ? one : many || one + 's'); }
function head(letter, right, title, deck) {
  return '<header class="head"><div class="kicker"><span>Section ' + letter + '</span><span>' + esc(right || '') + '</span></div><h1>' + esc(title) + '</h1>' + (deck ? '<p class="deck">' + esc(deck) + '</p>' : '') + '</header>';
}
function leader(k, v, small) { return '<div class="leader"><span class="k">' + esc(k) + '</span><span class="dot"></span><span class="v' + (small ? ' s' : '') + '">' + esc(v) + '</span></div>'; }
function nat(m, a) { return NAT ? NAT.call(m, a || {}) : Promise.reject(new Error('This page only works inside the Handset app.')); }
var slipTimer = null;
function flash(msg, bad) {
  slip.textContent = msg; slip.className = bad ? 'bad' : ''; slip.hidden = false;
  clearTimeout(slipTimer);
  slipTimer = setTimeout(function () { slip.hidden = true; }, 3800);
}

// ---------------------------------------------------------------- state
var lib = null, cons = null, up = null /* the live Handset's answer, or null */, probing = false, probed = false;
var selId = '', filter = '', setup = false, finds = null, scanning = false, bootT = Date.now(), stay = /stay/.test(location.hash || '');
var picCache = {}, picQueue = [], picBusy = 0;

function readLib() {
  return nat('store.get', {name: 'library.json'}).then(function (t) { try { return t ? JSON.parse(t) : null; } catch (e) { return null; } });
}

// ---------------------------------------------------------------- pictures (kept by the app, printed as halftone like the live page)
function unb64(s) { var b = atob(s), u = new Uint8Array(b.length); for (var i = 0; i < b.length; i++) u[i] = b.charCodeAt(i); return u.buffer; }
function paintPics() {
  var list = $('list');
  if (!list) return;
  Array.prototype.forEach.call(list.querySelectorAll('canvas[data-game]'), function (cv) {
    var id = cv.dataset.game, buf = picCache[id];
    if (buf && buf !== 'none') printPic(cv, buf, 3.1);
    else if (!buf && !cv.dataset.q) { cv.dataset.q = '1'; picQueue.push(cv); }
  });
  pump();
}
function pump() {
  while (picBusy < 3 && picQueue.length) {
    var cv = picQueue.shift(), id = cv.dataset.game;
    if (!document.body.contains(cv)) continue;
    picBusy++;
    (function (cv, id) {
      nat('store.getBin', {name: 'ic-' + id}).then(function (b) {
        picCache[id] = b ? unb64(b) : 'none';
        if (b && document.body.contains(cv)) printPic(cv, picCache[id], 3.1);
      }, function () { picCache[id] = 'none'; }).then(function () { picBusy--; pump(); });
    })(cv, id);
  }
}

// ---------------------------------------------------------------- the status stamp
function stamp() {
  if (!cons) return '';
  if (up) return '<div class="stamp on"><b>PS4 is on</b><span>Handset is open on the TV</span></div><div class="btns"><button class="btn red" data-go="open">Open Handset</button></div>';
  if (!probed) return '<div class="stamp wait"><b class="dots">Looking for the PS4</b><span>' + esc(cons.ip) + '</span></div>';
  var when_ = lib ? 'Copy from ' + when(lib.copied) : 'No copy yet';
  return '<div class="stamp"><b>PS4 not answering</b><span>' + esc(when_) + '</span></div>';
}
function drawTop() { var el = $('top'); if (el) el.innerHTML = stamp(); }

// ---------------------------------------------------------------- the shelf
function shown() {
  return ((lib && lib.games) || []).filter(function (g) { return T.matches(g, filter); })
    .sort(function (a, b) { return T.compare(a.name, b.name); });
}
function addons(g) { return (g.dlc || []).length; }
function rowLine(g) {
  var bits = [g.id];
  if (g.appVer) bits.push('v' + g.appVer);
  if (addons(g)) bits.push(addons(g) + ' DLC');
  return bits.join(' · ');
}
function detail(g) {
  var h = '<div class="detail">';
  h += leader('Version', g.appVer || 'not reported');
  if (g.sysVer) h += leader('Needs firmware', g.sysVer);
  h += leader('Game files', g.size ? size(g.size) : 'not reported');
  h += leader('Patch', g.patch ? 'installed' + (g.patchSize ? ', ' + size(g.patchSize) : '') : 'none');
  h += leader('DLC', addons(g) ? String(addons(g)) : 'none');
  if (addons(g)) {
    h += '<div class="add">';
    g.dlc.forEach(function (d) { h += leader(d.name || d.id, d.size ? size(d.size) : '', true); });
    h += '</div>';
  }
  h += leader('Title number', g.id);
  h += leader(g.gone ? 'Last on the PS4' : 'Seen on the PS4', when(g.seen), true);
  if (g.gone) h += '<p class="note" style="margin:8px 0 0">No longer installed. It stays here until you clear the copy.</p>';
  else if (up) h += '<div class="btns"><button class="btn red" data-go="open">Open Handset</button></div>';
  return h + '</div>';
}
function drawList() {
  var el = $('list'), fb = $('findbox');
  if (!el) return;
  if (setup) { fb.hidden = true; el.innerHTML = setupHtml(); return; }
  var games = (lib && lib.games) || [], list = shown(), live = games.filter(function (g) { return !g.gone; }).length;
  fb.hidden = !games.length;
  var h = '';
  if (!lib) {
    h += head('B', '', 'Games', 'Your games, kept on this phone.');
    h += '<p class="empty">No copy yet. Open Handset while the PS4 is on and it copies your games here by itself.</p>';
    if (cons) h += '<div class="btns"><button class="btn ink" data-go="open">Open Handset</button></div>';
  } else {
    h += head('B', filter ? list.length + ' of ' + games.length : plural(live, 'title') + (games.length > live ? ', ' + (games.length - live) + ' gone' : ''), 'Games', 'Copied from the PS4 on ' + when(lib.copied) + '.');
    if (!list.length) h += '<p class="empty">Nothing matches that.</p>';
    var last = '', letters = games.length > 8;
    list.forEach(function (g) {
      var L = T.letter(g.name);
      if (letters && L !== last) { h += '<div class="letter">' + L + '</div>'; last = L; }
      h += '<button class="game' + (selId === g.id ? ' sel' : '') + (g.gone ? ' gone' : '') + '" data-go="pick:' + esc(g.id) + '"><span class="ic"><canvas data-game="' + esc(g.id) + '"></canvas></span><span><span class="nm" style="display:block">' + esc(g.name) + '</span><span class="id' + (g.gone ? ' warn' : '') + '" style="display:block">' + esc(g.gone ? 'No longer on the PS4' : rowLine(g)) + '</span></span><span class="chev"></span></button>';
      if (selId === g.id) h += detail(g);
    });
  }
  h += foot();
  el.innerHTML = h;
  paintPics();
}
function foot() {
  var h = '<div class="foot"><h2 class="sub" style="color:var(--ink)">This phone</h2>';
  h += cons ? leader('PS4 address', cons.ip + ':' + cons.port) : leader('PS4 address', 'not set');
  h += '<div class="btns"><button class="btn alt" data-go="setup">' + (cons ? 'Change console' : 'Find the PS4') + '</button>' + (cons ? '<button class="btn alt" data-go="again">Look again</button>' : '') + '</div></div>';
  return h + '<p class="colophon">Handset app ' + esc(appVer) + '. The shelf is a copy: refresh it from the Console page of the live Handset.</p>';
}
var appVer = '', platform = '';

// ---------------------------------------------------------------- setting up the console's address
function setupHtml() {
  var h = head('A', '', 'Find the PS4', 'Open Handset on the PS4 first, then look for it here.');
  h += '<div class="btns"><button class="btn red" data-go="find"' + (scanning ? ' disabled' : '') + '>' + (scanning ? 'Looking…' : 'Look on this Wi-Fi') + '</button></div>';
  if (finds) {
    if (!finds.length) h += '<p class="empty">Nothing answered. Is Handset open on the TV, and is this phone on the same Wi-Fi?' + (platform === 'ios' ? ' On an iPhone, also check Settings, Handset, Local Network.' : '') + '</p>';
    finds.forEach(function (f) { h += '<button class="found" data-go="use:' + esc(f.ip + ':' + f.port) + '"><span class="nm">' + esc(f.ip) + (f.port !== 7410 ? ':' + f.port : '') + '</span><span class="v">Handset ' + esc(f.version || '') + '</span></button>'; });
  }
  h += '<h2 class="sub" style="color:var(--ink)">Or type its address</h2><div class="find"><label for="ip">PS4</label><input id="ip" type="text" inputmode="decimal" autocomplete="off" autocapitalize="off" autocorrect="off" spellcheck="false" placeholder="192.168.1.24" value="' + esc(cons ? cons.ip + (cons.port !== 7410 ? ':' + cons.port : '') : '') + '"></div>';
  h += '<div class="btns"><button class="btn ink" data-go="typed">Use it</button>' + (lib || cons ? '<button class="btn alt" data-go="back">Back</button>' : '') + '</div>';
  h += '<p class="note" style="margin-top:10px">The address is on the TV, next to the QR code. If it ends in a port such as :7411, type that too.</p>';
  return h;
}
function useConsole(ip, port) {
  nat('console.set', {ip: ip, port: port}).then(function () {
    cons = {ip: ip, port: port}; setup = false; up = null; probed = false; stay = false; bootT = Date.now(); probeGen++;
    drawTop(); drawList(); probe();
  }, function (e) { flash(e.message, true); });
}

// ---------------------------------------------------------------- is the PS4 there?
var probeTimer = null, probeGen = 0;
function probe() {
  clearTimeout(probeTimer);
  if (!cons || probing) return;
  probing = true;
  var gen = probeGen, asked = cons;
  nat('console.probe', asked).then(function (r) { return r && r.app === 'Handset' ? r : null; }, function () { return null; }).then(function (r) {
    probing = false;
    if (gen !== probeGen) { probe(); return; }   // the console was changed while this was out: ask again, for the new one
    probed = true;
    var was = !!up;
    up = r;
    if (r && !stay && !setup && Date.now() - bootT < 3500) {   // right at launch: straight into Handset
      nat('nav.console').then(null, function (e) { flash(e.message, true); drawTop(); next(); });
      return;
    }
    drawTop();
    if (!!up !== was && !setup) drawList();   // the card's "Open Handset" button comes and goes with it
    next();
  });
  function next() {
    // nothing is asked while the app is in the background; coming back to the front asks again (see visibilitychange)
    probeTimer = setTimeout(function () { if (!document.hidden) probe(); }, up ? 10000 : 5000);
  }
}

// ---------------------------------------------------------------- actions
function act(a) {
  var i = a.indexOf(':'), verb = i < 0 ? a : a.slice(0, i), arg = i < 0 ? '' : a.slice(i + 1);
  switch (verb) {
    case 'pick': selId = selId === arg ? '' : arg; drawList(); var el = document.querySelector('.detail'); if (el && el.scrollIntoView) el.scrollIntoView({block: 'nearest', behavior: 'smooth'}); return;
    case 'open': nat('nav.console').then(null, function (e) { flash(e.message, true); }); return;
    case 'again': up = null; probed = false; drawTop(); probe(); return;
    case 'setup': setup = true; finds = null; drawList(); window.scrollTo(0, 0); return;
    case 'back': setup = false; drawList(); probe(); return;
    case 'find':
      if (scanning) return;
      scanning = true; finds = null; drawList();
      nat('console.find').then(function (r) { finds = r || []; }, function (e) { finds = []; flash(e.message, true); }).then(function () { scanning = false; drawList(); });
      return;
    case 'use': { var k = arg.lastIndexOf(':'); useConsole(arg.slice(0, k), +arg.slice(k + 1) || 7410); return; }
    case 'typed': {
      var v = ($('ip').value || '').trim(), m = /^(\d{1,3}(?:\.\d{1,3}){3})(?::(\d{1,5}))?$/.exec(v);
      if (!m || m[1].split('.').some(function (x) { return +x > 255; })) { flash('That is not an address. It looks like 192.168.1.24', true); return; }
      if (m[2] && (+m[2] < 1 || +m[2] > 65535)) { flash('That port can not be right. Handset uses 7410, or the next number up if that one was busy.', true); return; }
      useConsole(m[1], m[2] ? +m[2] : 7410); return;
    }
  }
}
document.addEventListener('click', function (e) {
  var t = e.target.closest ? e.target.closest('[data-go]') : null;
  if (t && !t.disabled) act(t.getAttribute('data-go'));
});
document.addEventListener('input', function (e) {
  if (e.target.id === 'gFind') { filter = e.target.value; drawList(); }
});
document.addEventListener('visibilitychange', function () { if (!document.hidden && cons) { clearTimeout(probeTimer); probe(); } });

// ---------------------------------------------------------------- go
(function () { var d = new Date(); $('date').textContent = DAYS[d.getDay()] + ' ' + d.getDate() + ' ' + MONTHS[d.getMonth()]; })();
pg.innerHTML = '<div id="top"></div><div class="find" id="findbox" hidden><label for="gFind">Find</label><input id="gFind" type="search" autocomplete="off" autocapitalize="off" autocorrect="off" spellcheck="false" placeholder="a title or its number"></div><div id="list"></div>';
if (!NAT) {
  $('list').innerHTML = head('B', '', 'Games', 'Your games, kept on this phone.') + '<p class="empty">This page lives inside the Handset app for Android and iPhone.</p>';
} else {
  Promise.all([nat('app.info').catch(function () { return {}; }), nat('console.get').catch(function () { return null; }), readLib().catch(function () { return null; })]).then(function (r) {
    appVer = (r[0] && r[0].version) || '';
    platform = (r[0] && r[0].platform) || '';
    cons = r[1] && r[1].ip ? r[1] : null;
    lib = r[2];
    setup = !cons;
    drawTop(); drawList();
    if (cons) probe();
  });
}
})();
