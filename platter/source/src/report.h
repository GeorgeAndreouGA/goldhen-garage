#pragma once
#include "drive.h"
// Write a plain-text report. Returns 0 and the path written in out_path.
int report_write(const Drive *drives, int ndrives, const Mount *mounts, int nmounts, char *out_path, int out_sz);
