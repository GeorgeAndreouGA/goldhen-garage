// Handset - the little web server the phone talks to.
#pragma once
#include "common.h"

// Files the phone page is made of (index.html, app.js, ...), read into memory before the sandbox escape.
void server_add_asset(const std::string& path, const std::string& mime, const std::string& data);
// Starts listening on `port` or the next free one. Returns the port, or 0 on failure.
int server_start(int port, std::string& err);
// Cuts connections that have gone quiet. Call about once a second from the screen loop.
void server_reap();
