/* Handset: how game titles are sorted, filed under a letter and searched. Shared by the live phone page and the shelf, so both
   put "Ünravel" under U and let you find "Pokémon" by typing "pokemon". */
(function () {
'use strict';
var COLL = typeof Intl !== 'undefined' && Intl.Collator ? new Intl.Collator('en', {numeric: true}) : null;   // "Game 2" before "Game 10"
function fold(s) {   // lower case with the accents dropped
  s = String(s == null ? '' : s);
  try { s = s.normalize('NFD').replace(/[\u0300-\u036f]/g, ''); } catch (e) {}
  return s.toLowerCase().replace(/ß/g, 'ss').replace(/æ/g, 'ae').replace(/œ/g, 'oe').replace(/ø/g, 'o').replace(/đ/g, 'd').replace(/ł/g, 'l');
}
function key(name) { return fold(name).replace(/^[^a-z0-9]+/, ''); }   // what a title is filed under: no accents, no leading quote marks
function cmp(a, b) { return COLL ? COLL.compare(a, b) : a < b ? -1 : a > b ? 1 : 0; }
window.HandsetTitles = {
  fold: fold,
  letter: function (name) { var c = key(name).charAt(0); return /[a-z]/.test(c) ? c.toUpperCase() : '#'; },
  compare: function (a, b) { return cmp(key(a), key(b)) || cmp(String(a), String(b)); },
  matches: function (g, q) { q = fold(q).trim(); return !q || fold(g.name).indexOf(q) >= 0 || String(g.id).toLowerCase().indexOf(q) >= 0; }
};
})();
