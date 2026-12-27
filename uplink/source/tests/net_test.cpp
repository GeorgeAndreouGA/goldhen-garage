// The HTTPS client against a server that stops reading half way through an upload (tests/mock_stall.py): cancelling must
// take effect at once, and so must giving up after a timeout.
//   net_test <ca.pem> <port>
#include "../src/net.h"
#include <stdio.h>
#include <sys/time.h>

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

static double now() { struct timeval tv; gettimeofday(&tv, nullptr); return tv.tv_sec + tv.tv_usec / 1e6; }

int main(int argc, char** argv)
{
    if (argc < 3) return 2;
    std::string pem, err;
    if (!read_text_file(argv[1], pem) || !net_load_ca(pem, err)) { printf("CA: %s\n", err.c_str()); return 2; }
    std::vector<uint8_t> body(32u << 20, 7);
    HttpRequest rq;
    rq.method = "PUT";
    rq.url = std::string("https://127.0.0.1:") + argv[2] + "/upload";
    rq.body = body.data();
    rq.body_len = body.size();
    HttpResponse rs;

    // the user presses O one second in; the per-write timeout is the 20 s an upload might use
    double t0 = now();
    rq.timeout_ms = 20000;
    rq.cancel = [&]() { return now() - t0 > 1.0; };
    bool ok = http_do(rq, rs, err);
    double took = now() - t0;
    CHECK(!ok && err == "cancelled", "cancel: ok=%d err=%s", ok, err.c_str());
    CHECK(took < 3.0, "cancel took %.1f s", took);
    printf("cancelled after %.1f s (%s)\n", took, err.c_str());

    // nobody cancels: the timeout is waited for once, not again while the connection is being closed
    rq.cancel = nullptr;
    rq.timeout_ms = 3000;
    t0 = now();
    ok = http_do(rq, rs, err);
    took = now() - t0;
    CHECK(!ok, "a stalled upload succeeded");
    CHECK(took < 5.0, "a 3 s timeout took %.1f s", took);
    printf("gave up after %.1f s (%s)\n", took, err.c_str());

    printf(fails ? "NET TESTS FAILED (%d)\n" : "NET TESTS OK\n", fails);
    return fails ? 1 : 0;
}
