// Lumen: finding the installed models (folders with model.idx + model.json) for the picker.
#pragma once
#include "ui.h"
int models_scan(ModelCard* cards, int max);   // sorted by size; returns the count
