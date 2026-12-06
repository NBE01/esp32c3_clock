#pragma once

#include "settings.h"

Settings defaultSettings();
Settings loadSettings();
bool saveSettings(const Settings &settings);
