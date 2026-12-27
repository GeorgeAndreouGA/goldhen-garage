// Handset - turn the PS4 into something a phone can drive: launch games, send files, trade notes.
#include "common.h"
#include "platform.h"
#include "app.h"
#include "server.h"
#include "tv.h"
#include "print.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <exception>

static void load_assets(const std::string& dir)
{
    struct A { const char* file; const char* mime; };
    static const A list[] = {
        {"index.html", "text/html; charset=utf-8"},
        {"app.js", "text/javascript; charset=utf-8"},
        {"halftone.js", "text/javascript; charset=utf-8"},
        {"titles.js", "text/javascript; charset=utf-8"},
        {"native.js", "text/javascript; charset=utf-8"},
        {"style.css", "text/css; charset=utf-8"},
        {"gothic.woff2", "font/woff2"},
        {"serif.woff2", "font/woff2"},
        {"serif-italic.woff2", "font/woff2"},
        {"paper.png", "image/png"},
        {"manifest.webmanifest", "application/manifest+json"},
        {"icon.png", "image/png"},
    };
    for (auto& a : list) {
        std::string d;
        if (read_text_file(path_join(dir, a.file), d)) server_add_asset(std::string("/") + a.file, a.mime, d);
        else logf("asset missing: %s", a.file);
    }
}

int main()
{
    setvbuf(stdout, NULL, _IONBF, 0);
#ifdef __PS4__
    const std::string assets = "/app0/assets/misc";
#else
    const std::string assets = getenv("HANDSET_ASSETS") ? getenv("HANDSET_ASSETS") : "assets/misc";
#endif
    // Everything that lives in the package is read first: /app0 disappears from view once platform_init() escapes the sandbox.
    std::string err;
    std::string index_probe;
    bool assets_ok = read_text_file(path_join(assets, "index.html"), index_probe);
    // the assets go into the server's table, which is plain memory, so reading them now is safe
    load_assets(assets);
    // the TV's fonts and paper too
    std::string pr_err;
    bool paper_ok = pr_load(path_join(path_dirname(assets), "fonts"), path_join(assets, "paper.png"), pr_err);

    bool ok = platform_init(err);
    log_init(path_join(platform_data_dir(), "handset.log"));
    crash_init();
    crumb_set(0, "screen and start-up");
    if (!assets_ok) logf("The phone page is missing from the package (looked in %s)", assets.c_str());
    if (!paper_ok) logf("%s", pr_err.c_str());

    std::string verr;
    if (!tv_init(verr)) {
        logf("TV init failed: %s", verr.c_str());
        platform_notify("Handset: " + verr);
        platform_exit();
        return 1;
    }
    if (!ok) {
        logf("Platform init failed: %s", err.c_str());
        tv_set_error(err);
        while (!tv_wants_quit()) tv_frame();
        return 1;
    }
    if (!assets_ok) {
        tv_set_error("The phone page is missing from the package. Reinstall Handset.");
        while (!tv_wants_quit()) tv_frame();
        return 1;
    }

    NetInfo net;
    platform_net_info(net);
    int port = server_start(7410, err);
    if (!port) {
        logf("server: %s", err.c_str());
        tv_set_error("The web server could not start: " + err);
        while (!tv_wants_quit()) tv_frame();
        return 1;
    }
    app_init(net.ok ? net.ip_str : "", port);
    local_mkdirs(platform_path("/data/handset/inbox"));
    games_scan(true);
    games_load_icons_async();
    ev_add("Handset is ready", C);
#ifndef __PS4__
    logf("open http://127.0.0.1:%d/#%s", port, g.key.c_str());
#endif

    double last_net = now_s();
    int frame_errors = 0;
    while (!tv_wants_quit()) {
        try {
            tv_frame();
        } catch (const std::exception& e) {   // one bad frame must not end the app
            if (frame_errors++ < 5) logf("screen: a frame failed with an exception: %s", e.what());
        } catch (...) {
            if (frame_errors++ < 5) logf("screen: a frame failed with an unknown exception");
        }
        server_reap();
        if (now_s() - last_net > 4.0) {   // the console's address can change (Wi-Fi came up, a cable was plugged in)
            last_net = now_s();
            NetInfo n2;
            if (platform_net_info(n2) && n2.ip_str != g.ip) {
                Lock l(g.m);
                g.ip = n2.ip_str;
                g.rev++;
            }
        }
    }
    tv_shutdown();
    platform_shutdown();
    platform_exit();
    return 0;
}
