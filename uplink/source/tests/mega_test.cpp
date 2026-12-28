// Drives the MEGA provider against tests/mock_mega.py: which folder uploads go to, resuming, shared folders, and what does
// (and does not) sign the user out. Run by tests/run_mega_test.sh.
//   mega_test <port> <tls-port> <ca.pem> <workdir>
#include "../src/cloud.h"
#include "../src/net.h"
#include "../src/store.h"
#include "../third_party/cJSON.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <utime.h>
#include <unistd.h>
#include <sys/wait.h>

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); fails++; } else printf("ok   %s\n", #c); } while (0)

static std::string base, work;

static std::string ctl(const std::string& method, const std::string& path, const std::string& body)
{
    HttpRequest rq;
    rq.method = method;
    rq.url = base + path;
    rq.body = (const uint8_t*)body.data();
    rq.body_len = body.size();
    HttpResponse rs;
    std::string err;
    if (!http_do(rq, rs, err)) { printf("mock not reachable: %s\n", err.c_str()); exit(2); }
    return rs.body;
}

static cJSON* mock_state() { return cJSON_Parse(ctl("GET", "/_state", "").c_str()); }

static int count_log(const char* what)
{
    cJSON* s = mock_state();
    int n = 0;
    for (cJSON* c = cJSON_GetObjectItem(s, "log")->child; c; c = c->next) {
        std::string v = c->valuestring;
        if (v == what || v.compare(0, strlen(what) + 1, std::string(what) + " ") == 0) n++;
    }
    cJSON_Delete(s);
    return n;
}

static std::string last_parent(int type)
{
    cJSON* s = mock_state();
    std::string p;
    for (cJSON* c = cJSON_GetObjectItem(s, "made")->child; c; c = c->next)
        if (cJSON_GetObjectItem(c, "t")->valueint == type) p = cJSON_GetObjectItem(c, "parent")->valuestring;
    cJSON_Delete(s);
    return p;
}

static void sign_in_state()
{
    uint8_t master[16];
    for (int i = 0; i < 16; i++) master[i] = (uint8_t)i;
    store_remove_prefix("mega.");
    store_set("mega.email", "me@example.com");
    store_set("mega.sid", "SESSION");
    store_set("mega.master", base64url_encode(master, 16));
}

static std::string make_file(const std::string& name, size_t n, int seed, time_t mtime)
{
    std::string p = work + "/" + name;
    FILE* f = fopen(p.c_str(), "wb");
    for (size_t i = 0; i < n; i++) fputc((int)(i * 31 + (size_t)seed) & 255, f);
    fclose(f);
    struct utimbuf t = {mtime, mtime};
    utime(p.c_str(), &t);
    return p;
}

#define NODES(extra) "{\"reset\":true}", "{\"nodes\":[{\"h\":\"ROOT0000\",\"t\":2},{\"h\":\"BIN00000\",\"t\":4}" extra "]}"

static void mock_nodes(const char* reset_json, const char* nodes_json)
{
    ctl("POST", "/_ctl", reset_json);
    ctl("POST", "/_ctl", nodes_json);
}

// What a crash leaves behind: a child process starts the upload and is gone as soon as bytes are on the way.
static void die_while_sending(Provider* p, const std::string& file, const char* name)
{
    net_close_all();
    pid_t kid = fork();
    if (kid == 0) {
        UploadControl uc;
        uc.progress = [](uint64_t, uint64_t) { _exit(0); };
        std::string err;
        if (p->prepare(uc, err)) p->upload(file, name, uc, err);
        _exit(1);
    }
    int status = 0;
    waitpid(kid, &status, 0);
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0, "the child did not die mid-upload");
}

int main(int argc, char** argv)
{
    if (argc < 5) return 2;
    base = std::string("http://127.0.0.1:") + argv[1];
    work = argv[4];
    mkdir(work.c_str(), 0755);
    std::string err, ca;
    if (!read_text_file(argv[3], ca) || !net_load_ca(ca, err)) { printf("CA: %s\n", err.c_str()); return 2; }
    store_open(work + "/accounts.json");
    mega_api_url() = base + "/cs";
    Provider* p = cloud_provider("mega");
    UploadControl uc;

    printf("-- a folder that was deleted on MEGA (it is in the rubbish bin) is not uploaded into\n");
    mock_nodes(NODES(",{\"h\":\"OLDFOLD0\",\"p\":\"BIN00000\",\"t\":1,\"name\":\"PS4 Uplink\"}"));
    sign_in_state();
    store_set("mega.folder", "OLDFOLD0");
    std::string small = make_file("small.bin", 5000, 1, 1700000000);
    CHECK(p->prepare(uc, err), "prepare: %s", err.c_str());
    CHECK(p->upload(small, "small.bin", uc, err), "upload: %s", err.c_str());
    CHECK(last_parent(0) != "OLDFOLD0", "the file went into the rubbish bin");

    printf("-- a folder the user moved somewhere else in their drive is still used\n");
    mock_nodes(NODES(",{\"h\":\"GAMES000\",\"p\":\"ROOT0000\",\"t\":1,\"name\":\"Games\"},{\"h\":\"MOVED000\",\"p\":\"GAMES000\",\"t\":1,\"name\":\"PS4 Uplink\"}"));
    sign_in_state();
    store_set("mega.folder", "MOVED000");
    CHECK(p->prepare(uc, err), "prepare: %s", err.c_str());
    CHECK(p->upload(small, "small.bin", uc, err), "upload: %s", err.c_str());
    CHECK(last_parent(0) == "MOVED000", "uploaded into %s", last_parent(0).c_str());

    printf("-- folders you have shared with other people still show, and a shared PS4 Uplink is not made twice\n");
    mock_nodes(NODES(",{\"h\":\"SHARED00\",\"p\":\"ROOT0000\",\"t\":1,\"name\":\"PS4 Uplink\",\"share\":true}"));
    sign_in_state();
    CHECK(p->prepare(uc, err), "prepare: %s", err.c_str());
    CHECK(last_parent(1).empty(), "a second PS4 Uplink folder was created");
    CHECK(p->browse_open(uc, err), "browse_open: %s", err.c_str());
    std::vector<CloudEntry> ents;
    CHECK(p->list("", ents, uc, err) && ents.size() == 1 && ents[0].name == "PS4 Uplink", "%zu entries listed", ents.size());

    printf("-- an interrupted upload is never carried on with a different file\n");
    mock_nodes(NODES(""));
    sign_in_state();
    CHECK(p->prepare(uc, err), "prepare: %s", err.c_str());
    // same size and same time stamp, like two parts of a split archive
    std::string a = make_file("part1.rar", 9u << 20, 1, 1700000000), b = make_file("part2.rar", 9u << 20, 2, 1700000000);
    ctl("POST", "/_ctl", "{\"fail\":{\"ul\":[null,-6]}}");   // part1: cut off after its first chunk
    CHECK(!p->upload(a, "part1.rar", uc, err), "part1 should have failed");
    ctl("POST", "/_ctl", "{\"fail\":{\"u\":[-1]}}");        // part2: fails before anything is sent
    CHECK(!p->upload(b, "part2.rar", uc, err), "part2 should have failed");
    int slots = count_log("u"), sent = count_log("ul");
    CHECK(p->upload(b, "part2.rar", uc, err), "part2 again: %s", err.c_str());
    CHECK(count_log("u") == slots + 1 && count_log("ul") == sent + 3, "part2 was not sent as its own file (%d new slots, %d chunks)",
          count_log("u") - slots, count_log("ul") - sent);

    printf("-- an interrupted upload of the same file is still carried on where it stopped\n");
    mock_nodes(NODES(""));
    sign_in_state();
    CHECK(p->prepare(uc, err), "prepare: %s", err.c_str());
    ctl("POST", "/_ctl", "{\"fail\":{\"ul\":[null,-6]}}");
    CHECK(!p->upload(a, "part1.rar", uc, err), "should have failed");
    slots = count_log("u"); sent = count_log("ul");
    CHECK(p->upload(a, "part1.rar", uc, err), "again: %s", err.c_str());
    CHECK(count_log("u") == slots && count_log("ul") == sent + 2, "%d new slots, %d chunks", count_log("u") - slots, count_log("ul") - sent);

    printf("-- an upload the app twice died in is not tried a third time: it starts again\n");
    mock_nodes(NODES(""));
    sign_in_state();
    CHECK(p->prepare(uc, err), "prepare: %s", err.c_str());
    ctl("POST", "/_ctl", "{\"fail\":{\"ul\":[null,-6]}}");
    CHECK(!p->upload(a, "part1.rar", uc, err), "should have failed");
    die_while_sending(p, a, "part1.rar");
    store_open(work + "/accounts.json");   // the next launch reads what the dead one left
    CHECK(store_get("mega.resume.tries") == "1", "tries = %s", store_get("mega.resume.tries").c_str());
    die_while_sending(p, a, "part1.rar");
    store_open(work + "/accounts.json");
    CHECK(store_get("mega.resume.tries") == "2", "tries = %s", store_get("mega.resume.tries").c_str());
    slots = count_log("u");
    CHECK(p->upload(a, "part1.rar", uc, err), "third time: %s", err.c_str());
    CHECK(count_log("u") == slots + 1, "it carried on with the state that had killed it twice");

    printf("-- a half-sent upload saved by 1.05 or earlier is not carried on\n");
    mock_nodes(NODES(""));
    sign_in_state();
    CHECK(p->prepare(uc, err), "prepare: %s", err.c_str());
    ctl("POST", "/_ctl", "{\"fail\":{\"ul\":[null,-6]}}");
    CHECK(!p->upload(a, "part1.rar", uc, err), "should have failed");
    store_remove_prefix("mega.resume.format");   // what 1.05 wrote had no format mark
    store_remove_prefix("mega.resume.tries");
    slots = count_log("u");
    CHECK(p->upload(a, "part1.rar", uc, err), "again: %s", err.c_str());
    CHECK(count_log("u") == slots + 1, "it carried on with an old state");

    printf("-- when only the last step failed, trying again does not send the file again\n");
    mock_nodes(NODES(""));
    sign_in_state();
    CHECK(p->prepare(uc, err), "prepare: %s", err.c_str());
    std::string big = make_file("video.mp4", 9u << 20, 3, 1700000100);
    ctl("POST", "/_ctl", "{\"fail\":{\"p\":[-1]}}");
    CHECK(!p->upload(big, "video.mp4", uc, err), "should have failed");
    sent = count_log("ul");
    CHECK(p->upload(big, "video.mp4", uc, err), "again: %s", err.c_str());
    CHECK(count_log("ul") == sent, "%d more chunks were sent", count_log("ul") - sent);

    printf("-- a full account does not make it send everything twice\n");
    mock_nodes(NODES(""));
    sign_in_state();
    CHECK(p->prepare(uc, err), "prepare: %s", err.c_str());
    ctl("POST", "/_ctl", "{\"fail\":{\"p\":[-17,-17]}}");
    CHECK(!p->upload(big, "video.mp4", uc, err), "should have failed");
    sent = count_log("ul");
    CHECK(!p->upload(big, "video.mp4", uc, err), "should have failed again");
    CHECK(count_log("ul") == sent, "%d chunks were sent again", count_log("ul") - sent);

    printf("-- only a dead session signs you out\n");
    mock_nodes(NODES(""));
    sign_in_state();
    mega_api_url() = std::string("https://127.0.0.1:") + argv[2] + "/cs";   // a certificate that has run out: a wrong console clock
    bool ok = p->prepare(uc, err);
    CHECK(!ok && err.find("certificate") != std::string::npos, "expected a certificate error, got %s", err.c_str());
    CHECK(p->signed_in(), "a certificate problem signed the user out");
    ok = p->browse_open(uc, err);
    CHECK(!ok && p->signed_in(), "a certificate problem signed the user out (receive)");
    mega_api_url() = base + "/cs";
    ctl("POST", "/_ctl", "{\"ug_error\":-15}");
    CHECK(!p->prepare(uc, err), "a dead session should fail");
    CHECK(!p->signed_in(), "a dead session should sign the user out");

    printf(fails ? "MEGA TESTS FAILED (%d)\n" : "MEGA TESTS OK\n", fails);
    return fails ? 1 : 0;
}
