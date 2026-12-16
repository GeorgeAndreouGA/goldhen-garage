// Handset - the pages shown on the TV (teletext look) and the controller that drives them.
#pragma once
#include "common.h"

// Opens the window and the controller. Call after platform_init().
bool tv_init(std::string& err);
void tv_shutdown();
// One pass of the main loop: reads the controller, draws if anything changed, naps ~33 ms.
void tv_frame();
// Draws the current page again without reading input (used while the system keyboard is up).
void tv_present();
bool tv_wants_quit();
// Shows a full-screen "can't start" page with this text.
void tv_set_error(const std::string& msg);

// Host test builds: save the current frame as a PPM file.
bool tv_screenshot(const std::string& path);
