package com.goldhengarage.handset;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.fail;

import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;

import java.io.File;
import java.io.IOException;
import java.util.Base64;

public class StoreTest {
    @Rule public TemporaryFolder tmp = new TemporaryFolder();

    @Test
    public void textRoundTripAndOverwrite() throws Exception {
        Store s = new Store(new File(tmp.getRoot(), "copy"));
        assertNull(s.getText("library.json"));
        s.putText("library.json", "{\"a\":\"caf\u00e9 \u30cf\"}");
        assertEquals("{\"a\":\"caf\u00e9 \u30cf\"}", s.getText("library.json"));
        s.putText("library.json", "{}");
        assertEquals("{}", s.getText("library.json"));
    }

    @Test
    public void binaryRoundTrip() throws Exception {
        Store s = new Store(new File(tmp.getRoot(), "copy"));
        byte[] pic = new byte[49156];
        for (int i = 0; i < pic.length; i++) pic[i] = (byte) (i * 31);
        String b64 = Base64.getEncoder().encodeToString(pic);
        s.putBase64("ic-CUSA10007", b64);
        assertEquals(b64, s.getBase64("ic-CUSA10007"));
        assertNull(s.getBase64("ic-CUSA99999"));
    }

    @Test
    public void refusesNamesThatEscapeTheFolder() throws Exception {
        Store s = new Store(new File(tmp.getRoot(), "copy"));
        for (String bad : new String[] {"../x", "a/b", ".hidden", "", "x y", "a\\b", null}) {
            try { s.putText(bad, "x"); fail("accepted " + bad); } catch (IOException expected) { }
        }
    }

    @Test(expected = IOException.class)
    public void refusesBrokenBase64() throws Exception {
        new Store(new File(tmp.getRoot(), "copy")).putBase64("ic-X", "***not base64***");
    }
}
