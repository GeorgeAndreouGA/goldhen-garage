package com.goldhengarage.handset;

import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.content.SharedPreferences;
import android.net.Uri;
import android.os.Bundle;
import android.util.Base64;
import android.util.Log;
import android.webkit.JavascriptInterface;
import android.webkit.ValueCallback;
import android.webkit.WebChromeClient;
import android.webkit.WebResourceError;
import android.webkit.WebResourceRequest;
import android.webkit.WebResourceResponse;
import android.webkit.WebSettings;
import android.webkit.WebView;
import android.webkit.WebViewClient;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.net.Inet4Address;
import java.net.HttpURLConnection;
import java.net.InetAddress;
import java.net.NetworkInterface;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Collections;
import java.util.Enumeration;
import java.util.List;
import java.util.concurrent.Callable;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.Future;
import java.util.regex.Pattern;

/**
 * Handset for Android: a full-screen WebView with two kinds of page.
 *  - the shelf, carried inside the app (assets/www), which shows the copy of the library with the PS4 off;
 *  - the live Handset page, served by the PS4 itself at the address the user set.
 * Both talk to the phone through one small bridge (see assets/www/native.js for the list of calls).
 */
public class MainActivity extends Activity {
    private static final String TAG = "Handset";
    // The shelf is served to the WebView from the app's assets under a made-up https name ("invalid" never resolves, so
    // nothing here can reach the network).
    private static final String APP_HOST = "app.handset.invalid";
    private static final String SHELF = "https://" + APP_HOST + "/shelf.html";
    private static final int PICK = 41;
    private static final Pattern IPV4 = Pattern.compile("^\\d{1,3}(\\.\\d{1,3}){3}$");
    private static final Pattern FILE_NAME = Pattern.compile("^[A-Za-z0-9_-][A-Za-z0-9_.-]{0,79}$");

    private WebView web;
    private SharedPreferences prefs;
    private ValueCallback<Uri[]> chooser;
    private final ExecutorService pool = Executors.newCachedThreadPool();
    private String versionName = "";

    @Override
    protected void onCreate(Bundle b) {
        super.onCreate(b);
        prefs = getSharedPreferences("handset", MODE_PRIVATE);
        try { versionName = getPackageManager().getPackageInfo(getPackageName(), 0).versionName; } catch (Exception e) { versionName = ""; }

        web = new WebView(this);
        setContentView(web);
        WebSettings s = web.getSettings();
        s.setJavaScriptEnabled(true);
        s.setDomStorageEnabled(true);
        s.setAllowFileAccess(false);
        s.setAllowContentAccess(true);
        s.setSupportZoom(false);
        s.setBuiltInZoomControls(false);
        s.setTextZoom(100);
        s.setSupportMultipleWindows(false);
        s.setUserAgentString(s.getUserAgentString() + " HandsetApp/" + versionName);
        web.setOverScrollMode(WebView.OVER_SCROLL_NEVER);
        web.addJavascriptInterface(new Bridge(), "HandsetAndroid");
        web.setWebViewClient(new Client());
        web.setWebChromeClient(new Chrome());
        web.setDownloadListener((url, ua, cd, mime, len) -> external(Uri.parse(url)));

        if (b != null) web.restoreState(b);
        else web.loadUrl(SHELF);
    }

    @Override
    protected void onSaveInstanceState(Bundle out) {
        super.onSaveInstanceState(out);
        web.saveState(out);
    }

    @Override protected void onResume() { super.onResume(); web.onResume(); }
    @Override protected void onPause() { web.onPause(); super.onPause(); }

    @Override
    protected void onDestroy() {
        pool.shutdownNow();
        if (web != null) { web.removeJavascriptInterface("HandsetAndroid"); web.destroy(); }
        super.onDestroy();
    }

    @Override
    public void onBackPressed() {
        String cur = web.getUrl();
        if (cur != null && isConsole(Uri.parse(cur))) { web.loadUrl(SHELF + "#stay"); return; }   // from the live page back to the shelf
        super.onBackPressed();
    }

    // ---------------------------------------------------------------- which pages may open here

    private String consoleIp() { return prefs.getString("ip", ""); }
    private int consolePort() { return prefs.getInt("port", 7410); }

    private boolean isConsole(Uri u) {
        String ip = consoleIp();
        return u != null && "http".equals(u.getScheme()) && !ip.isEmpty() && ip.equals(u.getHost())
                && (u.getPort() == -1 ? 80 : u.getPort()) == consolePort();
    }

    private void external(Uri u) {
        if (u == null || (!"http".equals(u.getScheme()) && !"https".equals(u.getScheme()))) return;
        try { startActivity(new Intent(Intent.ACTION_VIEW, u)); } catch (ActivityNotFoundException e) { Log.w(TAG, "no app for " + u); }
    }

    private static String mimeOf(String p) {
        if (p.endsWith(".html")) return "text/html";
        if (p.endsWith(".js")) return "text/javascript";
        if (p.endsWith(".css")) return "text/css";
        if (p.endsWith(".woff2")) return "font/woff2";
        if (p.endsWith(".png")) return "image/png";
        return "application/octet-stream";
    }

    private class Client extends WebViewClient {
        @Override
        public WebResourceResponse shouldInterceptRequest(WebView v, WebResourceRequest r) {
            Uri u = r.getUrl();
            if (!"https".equals(u.getScheme()) || !APP_HOST.equals(u.getHost())) return null;
            String p = u.getPath();
            if (p == null || p.equals("/")) p = "/shelf.html";
            try {
                if (p.contains("..")) throw new IOException("no");
                InputStream in = getAssets().open("www" + p);
                return new WebResourceResponse(mimeOf(p), "utf-8", in);
            } catch (IOException e) {
                return new WebResourceResponse("text/plain", "utf-8", 404, "Not Found", null, new ByteArrayInputStream(new byte[0]));
            }
        }

        @Override
        public boolean shouldOverrideUrlLoading(WebView v, WebResourceRequest r) {
            Uri u = r.getUrl();
            if (APP_HOST.equals(u.getHost())) return false;
            if (isConsole(u)) {
                if ("/api/get".equals(u.getPath())) { external(u); return true; }   // saving a picture or clip: the phone's browser downloads it
                return false;
            }
            external(u);
            return true;
        }

        @Override
        public void onReceivedError(WebView v, WebResourceRequest r, WebResourceError e) {
            // The PS4 went off between the check and the load: back to the shelf instead of a browser error page.
            if (r.isForMainFrame() && isConsole(r.getUrl())) v.post(() -> v.loadUrl(SHELF + "#stay"));
        }
    }

    private class Chrome extends WebChromeClient {
        @Override
        public boolean onShowFileChooser(WebView w, ValueCallback<Uri[]> cb, FileChooserParams p) {
            if (chooser != null) chooser.onReceiveValue(null);
            chooser = cb;
            Intent i = new Intent(Intent.ACTION_GET_CONTENT);
            i.addCategory(Intent.CATEGORY_OPENABLE);
            i.setType("*/*");
            i.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
            try {
                startActivityForResult(Intent.createChooser(i, "Send to the PS4"), PICK);
            } catch (Exception e) {
                chooser = null;
                cb.onReceiveValue(null);
                return false;
            }
            return true;
        }
    }

    @Override
    protected void onActivityResult(int req, int res, Intent data) {
        if (req == PICK && chooser != null) {
            chooser.onReceiveValue(WebChromeClient.FileChooserParams.parseResult(res, data));
            chooser = null;
            return;
        }
        super.onActivityResult(req, res, data);
    }

    // ---------------------------------------------------------------- the bridge to the pages

    private class Bridge {
        @JavascriptInterface
        public void post(final int id, final String method, final String args) {
            pool.execute(() -> {
                try {
                    reply(id, true, call(method, new JSONObject(args)));
                } catch (Exception e) {
                    reply(id, false, e.getMessage() == null ? e.toString() : e.getMessage());
                }
            });
        }
    }

    private void reply(int id, boolean ok, Object payload) {
        String lit;
        if (payload == null || payload == JSONObject.NULL) lit = "null";
        else if (payload instanceof String) lit = JSONObject.quote((String) payload);
        else lit = payload.toString();   // Boolean, JSONObject, JSONArray
        final String js = "window.__hsReply(" + id + "," + ok + "," + lit + ")";
        runOnUiThread(() -> { if (web != null) web.evaluateJavascript(js, null); });
    }

    private Object call(String method, JSONObject a) throws Exception {
        switch (method) {
            case "app.info": {
                JSONObject o = new JSONObject();
                o.put("platform", "android");
                o.put("version", versionName);
                return o;
            }
            case "store.get": {
                File f = storeFile(a.getString("name"));
                return f.exists() ? new String(readAll(f), StandardCharsets.UTF_8) : null;
            }
            case "store.put": {
                writeAtomic(storeFile(a.getString("name")), a.getString("text").getBytes(StandardCharsets.UTF_8));
                return Boolean.TRUE;
            }
            case "store.getBin": {
                File f = storeFile(a.getString("name"));
                return f.exists() ? Base64.encodeToString(readAll(f), Base64.NO_WRAP) : null;
            }
            case "store.putBin": {
                writeAtomic(storeFile(a.getString("name")), Base64.decode(a.getString("b64"), Base64.DEFAULT));
                return Boolean.TRUE;
            }
            case "console.get": {
                if (consoleIp().isEmpty()) return null;
                JSONObject o = new JSONObject();
                o.put("ip", consoleIp());
                o.put("port", consolePort());
                return o;
            }
            case "console.set": {
                String ip = a.getString("ip");
                int port = a.getInt("port");
                if (!IPV4.matcher(ip).matches() || port < 1 || port > 65535) throw new Exception("that is not an address");
                prefs.edit().putString("ip", ip).putInt("port", port).apply();
                return Boolean.TRUE;
            }
            case "console.probe": return probe(a.getString("ip"), a.getInt("port"), 1800);
            case "console.find": return find();
            case "nav.shelf": runOnUiThread(() -> web.loadUrl(SHELF + "#stay")); return Boolean.TRUE;
            case "nav.console": {
                if (consoleIp().isEmpty()) throw new Exception("no PS4 address set yet");
                final String url = "http://" + consoleIp() + ":" + consolePort() + "/";
                runOnUiThread(() -> web.loadUrl(url));
                return Boolean.TRUE;
            }
            case "open": external(Uri.parse(a.getString("url"))); return Boolean.TRUE;
            default: throw new Exception("unknown call " + method);
        }
    }

    // ---------------------------------------------------------------- files: the copy of the library

    private File storeFile(String name) throws IOException {
        if (!FILE_NAME.matcher(name).matches()) throw new IOException("bad file name");
        File dir = new File(getFilesDir(), "copy");
        if (!dir.isDirectory() && !dir.mkdirs()) throw new IOException("can not make the folder");
        return new File(dir, name);
    }

    private static byte[] readAll(File f) throws IOException {
        try (FileInputStream in = new FileInputStream(f); ByteArrayOutputStream out = new ByteArrayOutputStream()) {
            byte[] buf = new byte[16384];
            int n;
            while ((n = in.read(buf)) > 0) out.write(buf, 0, n);
            return out.toByteArray();
        }
    }

    private static void writeAtomic(File f, byte[] data) throws IOException {
        File tmp = new File(f.getPath() + ".tmp");
        try (FileOutputStream out = new FileOutputStream(tmp)) { out.write(data); out.getFD().sync(); }
        if (!tmp.renameTo(f)) throw new IOException("can not save " + f.getName());
    }

    // ---------------------------------------------------------------- looking for the PS4

    /** GET /ping, which every Handset answers without a code. Returns {ip, port, app, version} or null. */
    private static JSONObject probe(String ip, int port, int timeoutMs) {
        if (!IPV4.matcher(ip).matches() || port < 1 || port > 65535) return null;
        HttpURLConnection c = null;
        try {
            c = (HttpURLConnection) new URL("http://" + ip + ":" + port + "/ping").openConnection();
            c.setConnectTimeout(timeoutMs);
            c.setReadTimeout(timeoutMs);
            c.setUseCaches(false);
            if (c.getResponseCode() != 200) return null;
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            try (InputStream in = c.getInputStream()) {
                byte[] buf = new byte[512];
                int n, total = 0;
                while ((n = in.read(buf)) > 0 && total < 2048) { out.write(buf, 0, n); total += n; }
            }
            JSONObject j = new JSONObject(out.toString("UTF-8"));
            if (!"Handset".equals(j.optString("app"))) return null;
            j.put("ip", ip);
            j.put("port", port);
            return j;
        } catch (Exception e) {
            return null;
        } finally {
            if (c != null) c.disconnect();
        }
    }

    /** The first three numbers of this phone's Wi-Fi address ("192.168.1."), or null if it is not on a private network. */
    private static String wifiPrefix() {
        try {
            String best = null;
            Enumeration<NetworkInterface> ifs = NetworkInterface.getNetworkInterfaces();
            while (ifs != null && ifs.hasMoreElements()) {
                NetworkInterface ni = ifs.nextElement();
                if (!ni.isUp() || ni.isLoopback()) continue;
                String name = ni.getName();
                Enumeration<InetAddress> as = ni.getInetAddresses();
                while (as.hasMoreElements()) {
                    InetAddress ad = as.nextElement();
                    if (!(ad instanceof Inet4Address) || !ad.isSiteLocalAddress()) continue;
                    String h = ad.getHostAddress();
                    String pre = h.substring(0, h.lastIndexOf('.') + 1);
                    if (name.startsWith("wlan") || name.startsWith("eth")) return pre;
                    if (best == null) best = pre;
                }
            }
            return best;
        } catch (Exception e) {
            return null;
        }
    }

    private JSONArray find() throws Exception {
        JSONArray out = new JSONArray();
        String pre = wifiPrefix();
        if (pre == null) return out;
        ExecutorService ex = Executors.newFixedThreadPool(48);
        try {
            List<Future<JSONObject>> fs = new ArrayList<>();
            for (int i = 1; i <= 254; i++) {
                final String ip = pre + i;
                fs.add(ex.submit((Callable<JSONObject>) () -> probe(ip, 7410, 700)));
            }
            List<JSONObject> found = new ArrayList<>();
            for (Future<JSONObject> f : fs) { JSONObject o = f.get(); if (o != null) found.add(o); }
            Collections.sort(found, (x, y) -> x.optString("ip").compareTo(y.optString("ip")));
            for (JSONObject o : found) out.put(o);
        } finally {
            ex.shutdownNow();
        }
        return out;
    }
}
