/* Handset: prints a small RGB picture as a halftone. Shared by the phone page and by the phone app's shelf. */
// The console sends a small RGB picture; we print it as a halftone: coloured dots on a 45 degree screen, plus black dots on a
// second screen in the shadows, the way a cheap two-pass press does it. Dot size follows darkness, so white stays paper.
function printPic(cv, buf, pitch) {
  var dv = new DataView(buf), w = dv.getUint16(0, true), h = dv.getUint16(2, true), px = new Uint8Array(buf, 4);
  var dpr = Math.min(3, window.devicePixelRatio || 1);
  var cw = cv.clientWidth || 68, ch = cv.clientHeight || 68;
  cv.width = Math.round(cw * dpr); cv.height = Math.round(ch * dpr);
  var g = cv.getContext('2d'), W = cv.width, H = cv.height;
  g.clearRect(0, 0, W, H);
  var p = pitch * dpr, sc = Math.max(W / w, H / h), ox = (W - w * sc) / 2, oy = (H - h * sc) / 2;
  function at(x, y) {
    var sx = Math.max(0, Math.min(w - 1, Math.floor((x - ox) / sc))), sy = Math.max(0, Math.min(h - 1, Math.floor((y - oy) / sc))), i = (sy * w + sx) * 3;
    return [px[i], px[i + 1], px[i + 2]];
  }
  function screen(angle, fn) {
    var c = Math.cos(angle) * p, s = Math.sin(angle) * p, n = Math.ceil(Math.hypot(W, H) / p) + 2;
    for (var u = -n; u <= n; u++) for (var v = -n; v <= n; v++) {
      var x = W / 2 + u * c - v * s, y = H / 2 + u * s + v * c;
      if (x < -p || y < -p || x > W + p || y > H + p) continue;
      fn(x, y);
    }
  }
  var rmax = p * 0.74;
  screen(Math.PI / 4, function (x, y) {
    var c = at(x, y), lum = (0.299 * c[0] + 0.587 * c[1] + 0.114 * c[2]) / 255, d = Math.pow(Math.max(0, 1 - lum), 0.8) * 1.05;
    var r = rmax * Math.sqrt(Math.min(1, d));
    if (r < 0.45 * dpr) return;
    g.fillStyle = 'rgb(' + Math.round(c[0] * 0.78) + ',' + Math.round(c[1] * 0.78) + ',' + Math.round(c[2] * 0.78) + ')';
    g.beginPath(); g.arc(x, y, r, 0, 6.2832); g.fill();
  });
  screen(Math.PI / 12, function (x, y) {
    var c = at(x + 0.7 * dpr, y + 0.5 * dpr), lum = (0.299 * c[0] + 0.587 * c[1] + 0.114 * c[2]) / 255, d = (0.5 - lum) * 2;
    if (d <= 0) return;
    var r = rmax * 0.82 * Math.sqrt(Math.min(1, d));
    if (r < 0.45 * dpr) return;
    g.fillStyle = '#1b1a17';
    g.beginPath(); g.arc(x, y, r, 0, 6.2832); g.fill();
  });
}
