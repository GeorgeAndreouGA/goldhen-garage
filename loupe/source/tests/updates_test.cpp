// Update lookup tests: the address maths, the XML reader (on real answers from Sony's server), the certificate pinning
// (on the real certificate chain the server presents) and, when LOUPE_PROXY / LOUPE_LIVE are set, one live request.
#include "updates.h"
#include "upnet.h"
#include "platform.h"
#include "sfo.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails = 0, runs = 0;
#define CHECK(c) do { runs++; if (!(c)) { fails++; printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)

int main(int argc, char** argv)
{
    std::string fx = argc > 1 ? argv[1] : "tests/fixtures";
    // addresses: values computed independently with Python's hmac module
    CHECK(updates_url("CUSA00419") == "https://gs-sec.ww.np.dl.playstation.net/plo/np/CUSA00419/d5b7a32456606df00438f055e5af051b4eed76427ec299d9da6f5b13b0996c1f/CUSA00419-ver.xml");
    CHECK(updates_url("CUSA03041") == "https://gs-sec.ww.np.dl.playstation.net/plo/np/CUSA03041/f3bc1dbcdfc190b2efdda011bdd49cbe344c0ea418faf1b511616b8460f8a835/CUSA03041-ver.xml");
    CHECK(updates_url("CUSA00003").find("/4f2b4bc90e15342872d6754744099a8b291227f8d62bcfb44a45b62b3790ade8/") != std::string::npos);

    CHECK(updates_eligible("CUSA00419") && updates_eligible("PCAS00012") && !updates_eligible("EMBR00001") && !updates_eligible("CUSA0041") && !updates_eligible("CUSAABCDE"));

    // XML as the server really sends it
    std::string xml;
    Edition e;
    CHECK(read_text_file(fx + "/CUSA00419-ver.xml", xml));
    CHECK(updates_parse(xml, e));
    CHECK(e.latest == "01.57" && e.size == 52930871296ull && e.sys_ver == 324141056u && e.kind == "cumulative");
    CHECK(fw_text(e.sys_ver) == "13.52");
    Edition e2;
    CHECK(read_text_file(fx + "/CUSA03041-ver.xml", xml));
    CHECK(updates_parse(xml, e2));
    CHECK(e2.latest == "01.32" && fw_text(e2.sys_ver) == "11.02");
    // several packages: the highest version wins, wherever it sits
    Edition e3;
    CHECK(updates_parse("<titlepatch><tag><package version=\"01.09\" size=\"5\" system_ver=\"0\" type=\"patch\"/><package version=\"01.20\" size=\"9\" system_ver=\"150994944\" type=\"patch\"/><package version=\"01.12\" size=\"7\"/></tag></titlepatch>", e3));
    CHECK(e3.latest == "01.20" && e3.size == 9 && e3.sys_ver == 150994944u);
    Edition e4;
    CHECK(!updates_parse("<titlepatch titleid=\"CUSA1\"></titlepatch>", e4));
    CHECK(!updates_parse("", e4));

    CHECK(updates_compare("01.05", "01.57") == -1);
    CHECK(updates_compare("01.57", "01.57") == 0);
    CHECK(updates_compare("01.60", "01.57") == 1);
    CHECK(updates_compare("1.00", "01.01") == -1);
    CHECK(updates_compare("", "01.01") == 2);
    CHECK(updates_compare("01.10", "01.9") == 1);

    // the remembered copy survives a round trip
    std::vector<std::pair<std::string, Edition>> in, out;
    e.looked = true; e.found = true; e.when = 1797606669;
    in.push_back({"CUSA00419", e});
    updates_save("/tmp/loupe-upd-test.tsv", in);
    updates_load("/tmp/loupe-upd-test.tsv", out);
    CHECK(out.size() == 1 && out[0].first == "CUSA00419" && out[0].second.latest == "01.57" && out[0].second.size == e.size && out[0].second.sys_ver == e.sys_ver && out[0].second.when == e.when);

    // The pinned certificate chain: the leaf Sony's server presented on 2026-12-18 must verify against the embedded root for its
    // host, and must not for another host.
    std::string leaf;
    CHECK(read_text_file(fx + "/gs-sec-leaf.pem", leaf));
    std::string r = upnet_check_certificate(leaf, "gs-sec.ww.np.dl.playstation.net");
    if (!r.empty()) printf("certificate: %s\n", r.c_str());
    // The leaf is valid May 2025 - Jul 2028: this test needs the machine clock inside that window.
    CHECK(r.empty());
    CHECK(!upnet_check_certificate(leaf, "example.com").empty());
    std::string bad = leaf;
    bad[bad.find("MIID") + 40] ^= 1;   // damage a byte inside the certificate
    CHECK(!upnet_check_certificate(bad, "gs-sec.ww.np.dl.playstation.net").empty());

    if (getenv("LOUPE_LIVE")) {
        Edition l;
        bool ok = updates_fetch("CUSA00419", l, [] { return false; });
        printf("live: ok=%d found=%d latest=%s fw=%s err=%s\n", ok, l.found, l.latest.c_str(), fw_text(l.sys_ver).c_str(), l.err.c_str());
        CHECK(ok && l.found && !l.latest.empty());
        Edition none;
        ok = updates_fetch("CUSA99999", none, [] { return false; });
        printf("live (no such title): ok=%d found=%d err=%s\n", ok, none.found, none.err.c_str());
        CHECK(ok && !none.found);
    }
    printf("%d checks, %d failed\n", runs, fails);
    return fails ? 1 : 0;
}
