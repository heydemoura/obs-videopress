// SPDX-FileCopyrightText: 2026 Automattic Inc. and obs-videopress contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

// Stand-in for libobs: only the log levels.
enum { LOG_ERROR = 100, LOG_WARNING = 200, LOG_INFO = 300 };

extern "C" const char *obs_module_text(const char *key); // defined by the test
