// Offline check of MEGA's sign-in maths against vectors made by mega.py's crypto + pycryptodome.
//   mega_crypto_test <cacert.pem> tests/mega_vectors.json  (made by tests/gen_mega_vectors.py)
#include "../src/mega.h"
#include "../src/net.h"
#include <stdio.h>
#include <string.h>
#include "../third_party/cJSON.h"

static std::string hex(const std::vector<uint8_t>& v)
{
    std::string s;
    char b[4];
    for (uint8_t c : v) { snprintf(b, sizeof(b), "%02x", c); s += b; }
    return s;
}

int main(int argc, char** argv)
{
    std::string pem, js, err;
    read_text_file(argv[1], pem);
    read_text_file(argv[2], js);
    net_load_ca(pem, err);
    cJSON* root = cJSON_Parse(js.c_str());
    int bad = 0;
    for (const char* which : {"v1", "v2"}) {
        cJSON* v = cJSON_GetObjectItem(root, which);
        auto S = [&](const char* k) { cJSON* x = cJSON_GetObjectItem(v, k); return x && cJSON_IsString(x) ? std::string(x->valuestring) : std::string(); };
        int ver = (int)cJSON_GetObjectItem(v, "version")->valuedouble;
        std::vector<uint8_t> pk;
        std::string uh;
        if (!Mega::derive_login_keys(ver, S("email"), S("password"), S("salt"), pk, uh, err)) { printf("%s derive FAILED %s\n", which, err.c_str()); bad++; continue; }
        bool k_ok = hex(pk) == S("pw_key"), uh_ok = uh == S("uh");
        printf("%s: key %s, user hash %s\n", which, k_ok ? "OK" : "WRONG", uh_ok ? "OK" : "WRONG");
        bad += !k_ok + !uh_ok;
        if (ver == 2) {
            Mega m;
            if (!m.login_from_reply(S("reply"), pk, err)) { printf("v2 session FAILED: %s\n", err.c_str()); bad++; continue; }
            bool sid_ok = m.session().sid == S("sid"), mk_ok = hex(m.session().master) == S("master");
            printf("v2: master key %s, RSA session id %s\n", mk_ok ? "OK" : "WRONG", sid_ok ? "OK" : "WRONG");
            bad += !sid_ok + !mk_ok;
        }
    }
    printf(bad ? "FAILED\n" : "ALL OK\n");
    return bad ? 1 : 0;
}
