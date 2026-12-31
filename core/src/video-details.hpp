// SPDX-FileCopyrightText: 2026 Automattic Inc. and obs-videopress contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QString>

#include <optional>

namespace videopress {

// The values VideoPress uses for a video's privacy_setting.
enum class Privacy { Public = 0, Private = 1, SiteDefault = 2 };

struct VideoDetails {
	QString title;
	QString description;
	Privacy privacy = Privacy::SiteDefault;
};

// A change to an uploaded video. Only the fields that are set are sent.
struct VideoUpdate {
	qint64 mediaId = 0; // the attachment on the site
	QString guid;
	std::optional<QString> title;
	std::optional<QString> description;
	std::optional<Privacy> privacy;
};

} // namespace videopress
