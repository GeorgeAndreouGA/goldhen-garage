/* Handset: the way the page talks to the phone app (Android or iPhone) it is running inside. In an ordinary browser there is no
   app, window.HandsetNative stays null and nothing here does anything.
   native.call(method, args) answers with a promise. The methods the apps understand:
     app.info                      -> {platform, version}
     store.get / store.put         {name} / {name, text}      the copy of the library lives in a few files the app keeps
     store.getBin / store.putBin   {name} / {name, b64}       (pictures, as base64)
     console.get / console.set     {} / {ip, port}            the PS4 this phone belongs to
     console.probe                 {ip, port} -> {app, version} or null
     console.find                  {} -> [{ip, port, version}]   looks along the Wi-Fi for a Handset
     nav.shelf / nav.console       {} / {}                    switch between the app's own shelf and the live page
     open                          {url}                      hands a link to the phone's browser */
(function () {
'use strict';
var A = window.HandsetAndroid, I = window.webkit && window.webkit.messageHandlers && window.webkit.messageHandlers.handset;
if (!A && !I) { window.HandsetNative = null; return; }
var pending = {}, n = 0;
window.__hsReply = function (id, ok, payload) {
  var p = pending[id];
  delete pending[id];
  if (!p) return;
  if (ok) p.res(payload); else p.rej(new Error(String(payload)));
};
window.HandsetNative = {
  platform: A ? 'android' : 'ios',
  call: function (method, args) {
    if (I) return I.postMessage({method: method, args: args || {}}).catch(function (e) { throw e instanceof Error ? e : new Error(String(e)); });   // the phone answers with plain text
    return new Promise(function (res, rej) {
      var id = ++n;
      pending[id] = {res: res, rej: rej};
      try { A.post(id, method, JSON.stringify(args || {})); } catch (e) { delete pending[id]; rej(e); }
    });
  }
};
})();
