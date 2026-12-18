package com.goldhengarage.handset;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import org.json.JSONObject;
import org.junit.After;
import org.junit.Before;
import org.junit.Test;

import java.io.BufferedReader;
import java.io.InputStreamReader;
import java.io.OutputStream;
import java.net.InetAddress;
import java.net.ServerSocket;
import java.net.Socket;
import java.nio.charset.StandardCharsets;
import java.util.List;

public class NetTest {
    private ServerSocket server;
    private volatile String pingBody = "{\"app\":\"Handset\",\"version\":\"1.03\"}";
    private int port;

    @Before
    public void start() throws Exception {
        server = new ServerSocket(0, 50, InetAddress.getByName("127.0.0.7"));
        port = server.getLocalPort();
        Thread t = new Thread(() -> {
            while (!server.isClosed()) {
                try (Socket c = server.accept()) {
                    BufferedReader in = new BufferedReader(new InputStreamReader(c.getInputStream(), StandardCharsets.US_ASCII));
                    String line = in.readLine();
                    String l;
                    while ((l = in.readLine()) != null && !l.isEmpty()) { /* skip the headers */ }
                    OutputStream out = c.getOutputStream();
                    byte[] b = pingBody.getBytes(StandardCharsets.UTF_8);
                    boolean ok = line != null && line.startsWith("GET /ping ");
                    out.write(((ok ? "HTTP/1.1 200 OK" : "HTTP/1.1 404 Not Found") + "\r\nContent-Length: " + (ok ? b.length : 0) + "\r\nConnection: close\r\n\r\n").getBytes(StandardCharsets.US_ASCII));
                    if (ok) out.write(b);
                    out.flush();
                } catch (Exception e) { /* closed */ }
            }
        });
        t.setDaemon(true);
        t.start();
    }

    @After
    public void stop() throws Exception { server.close(); }

    @Test
    public void probeRecognisesHandset() {
        JSONObject j = Net.probe("127.0.0.7", port, 1500);
        assertNotNull(j);
        assertEquals("1.03", j.optString("version"));
        assertEquals("127.0.0.7", j.optString("ip"));
        assertEquals(port, j.optInt("port"));
    }

    @Test
    public void probeIgnoresOtherServersAndDeadPorts() {
        pingBody = "{\"app\":\"Something else\"}";
        assertNull(Net.probe("127.0.0.7", port, 1500));
        pingBody = "not json at all";
        assertNull(Net.probe("127.0.0.7", port, 1500));
        assertNull(Net.probe("127.0.0.7", 1, 300));
    }

    @Test
    public void probeRefusesBadAddresses() {
        assertNull(Net.probe("example.com", 80, 300));
        assertNull(Net.probe("999.1.1.1", 80, 300));
        assertNull(Net.probe("127.0.0.7", 0, 300));
        assertNull(Net.probe("127.0.0.7/x", 80, 300));
    }

    @Test
    public void validAddresses() {
        assertTrue(Net.validIpv4("192.168.1.24"));
        assertFalse(Net.validIpv4("192.168.1"));
        assertFalse(Net.validIpv4("192.168.1.256"));
        assertFalse(Net.validIpv4("a.b.c.d"));
        assertFalse(Net.validIpv4(null));
    }

    @Test
    public void findScansTheWholeRangeAndFindsTheOne() throws Exception {
        List<JSONObject> r = Net.find("127.0.0.", port, 600);
        assertEquals(1, r.size());
        assertEquals("127.0.0.7", r.get(0).optString("ip"));
    }
}
