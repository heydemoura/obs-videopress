// SPDX-FileCopyrightText: 2026 Automattic Inc. and obs-videopress contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "auto-remux.hpp"

#include <QFileInfo>

namespace videopress {

QString autoRemuxOutput(const QString &path, const AutoRemuxSettings &settings)
{
	// OBS leaves what its custom FFmpeg output writes alone, whatever the setting says.
	if (!settings.enabled || settings.customFfmpegOutput)
		return QString();
	if (settings.recordingFormat.startsWith(QLatin1String("fragmented")))
		return QString();

	const QString suffix = QFileInfo(path).suffix();
	const QString container = suffix.toLower();
	if (container != QLatin1String("mkv") && container != QLatin1String("flv") && container != QLatin1String("ts"))
		return QString();

	// ProRes does not go in an MP4: OBS writes a MOV instead.
	const bool prores = settings.videoCodec == QLatin1String("prores");
	return path.chopped(suffix.size()) + (prores ? QLatin1String("mov") : QLatin1String("mp4"));
}

} // namespace videopress
