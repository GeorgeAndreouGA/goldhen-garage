package com.goldhengarage.handset;

import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.InputStream;
import java.net.HttpURLConnection;
import java.net.Inet4Address;
import java.net.InetAddress;
import java.net.NetworkInterface;
import java.net.URL;
import java.util.ArrayList;
import java.util.Collections;
import java.util.Enumeration;
import java.util.List;
import java.util.concurrent.Callable;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.Future;
import java.util.regex.Pattern;

/** Looking for the PS4 on the Wi-Fi. No Android classes in here, so it can be tested on a plain JVM. */
final class Net {
    private static final Pattern IPV4 = Pattern.compile("^\\d{1,3}(\\.\\d{1,3}){3}$");

    private Net() {}

    static boolean validIpv4(String s) {
        if (s == null || !IPV4.matcher(s).matches()) return false;
        for (String p : s.split("\\.")) if (Integer.parseInt(p) > 255) return false;
        return true;
    }

    static boolean validPort(int p) { return p >= 1 && p <= 65535; }

    /** GET /ping, which every Handset answers without a code. Returns {ip, port, app, version} or null. */
    static JSONObject probe(String ip, int port, int timeoutMs) {
        if (!validIpv4(ip) || !validPort(port)) return null;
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
    static String wifiPrefix() {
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

    /** Asks every address under prefix ("192.168.1." gives .1 to .254) for a Handset on the port, 48 at a time. */
    static List<JSONObject> find(String prefix, int port, int timeoutMs) throws Exception {
        List<JSONObject> found = new ArrayList<>();
        if (prefix == null) return found;
        ExecutorService ex = Executors.newFixedThreadPool(48);
        try {
            List<Future<JSONObject>> fs = new ArrayList<>();
            for (int i = 1; i <= 254; i++) {
                final String ip = prefix + i;
                fs.add(ex.submit((Callable<JSONObject>) () -> probe(ip, port, timeoutMs)));
            }
            for (Future<JSONObject> f : fs) { JSONObject o = f.get(); if (o != null) found.add(o); }
        } finally {
            ex.shutdownNow();
        }
        Collections.sort(found, (x, y) -> x.optString("ip").compareTo(y.optString("ip")));
        return found;
    }
}
