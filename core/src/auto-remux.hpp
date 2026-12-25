// SPDX-FileCopyrightText: 2026 Automattic Inc. and obs-videopress contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QString>

namespace videopress {

// What decides where OBS's "Automatically remux to mp4" writes, read from the OBS profile
// and the recording output.
struct AutoRemuxSettings {
	bool enabled = false;
	bool customFfmpegOutput = false; // Advanced output, type "Custom Output (FFmpeg)"
	QString recordingFormat;         // RecFormat2, e.g. "mkv" or "fragmented_mp4"
	QString videoCodec;              // e.g. "h264" or "prores"
};

// The file worth waiting for once the recording at `path` is complete, or empty when it is
// uploaded as recorded. Follows OBSBasic::AutoRemux, for the containers that need it: an
// MP4 or MOV recording, fragmented or not, uploads fine as it is.
QString autoRemuxOutput(const QString &path, const AutoRemuxSettings &settings);

} // namespace videopress
