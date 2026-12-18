package com.goldhengarage.handset;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.Base64;
import java.util.regex.Pattern;

/** The few files the app keeps (the copy of the library and its pictures). No Android classes, so it can be tested on a plain JVM. */
final class Store {
    private static final Pattern NAME = Pattern.compile("^[A-Za-z0-9_-][A-Za-z0-9_.-]{0,79}$");
    private final File dir;

    Store(File dir) { this.dir = dir; }

    private File file(String name) throws IOException {
        if (name == null || !NAME.matcher(name).matches()) throw new IOException("bad file name");
        if (!dir.isDirectory() && !dir.mkdirs()) throw new IOException("can not make the folder");
        return new File(dir, name);
    }

    String getText(String name) throws IOException {
        File f = file(name);
        return f.isFile() ? new String(readAll(f), StandardCharsets.UTF_8) : null;
    }

    void putText(String name, String text) throws IOException { writeAtomic(file(name), text.getBytes(StandardCharsets.UTF_8)); }

    String getBase64(String name) throws IOException {
        File f = file(name);
        return f.isFile() ? Base64.getEncoder().encodeToString(readAll(f)) : null;
    }

    void putBase64(String name, String b64) throws IOException {
        byte[] data;
        try { data = Base64.getDecoder().decode(b64); } catch (IllegalArgumentException e) { throw new IOException("not base64"); }
        writeAtomic(file(name), data);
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
}
