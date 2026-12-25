// SPDX-FileCopyrightText: 2026 Automattic Inc. and obs-videopress contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "tus-upload.hpp"
#include "video-details.hpp"

#include <QDateTime>
#include <QList>
#include <QString>
#include <QUrl>

namespace videopress {

// One upload as it is written to disk. An upload that was running when OBS closed is stored
// as Queued, so it continues at the next start.
struct QueuedUpload {
	enum class State { Pending, Queued, Done, Failed, Cancelled };

	QString path;
	QString title;
	QString description;
	Privacy privacy = Privacy::SiteDefault;
	int unsentDetails = 0; // UploadController::Detail flags
	qint64 blogId = 0;
	bool blogChosen = false; // for this video, instead of the site shown in the dock
	State state = State::Pending;
	bool selected = false;
	bool fromRecording = false;
	qint64 durationMs = 0;
	QString resolutionLabel;
	// The file as it was when it was added. If either changed, the bytes already on the
	// server belong to another version of the file.
	qint64 size = 0;
	qint64 modifiedMs = 0;
	QString message;
	QString guid;
	qint64 mediaId = 0;
	QDateTime uploadedAt;
	bool processing = false; // VideoPress is still converting it
	bool ready = false;      // it plays; neither means we can't tell
	QUrl posterUrl;
	TusResumeState resume;
};

// JSON file in the plugin's config directory. The upload's key token is left out: it only
// lives for 30 minutes, and resuming asks the server for a new one anyway.
class UploadQueueStore {
public:
	static constexpr int kSchemaVersion = 1;
	static constexpr int kMaxFinished = 50;

	explicit UploadQueueStore(QString filePath);

	// A missing file is not an error: the queue is empty.
	bool load(QList<QueuedUpload> *uploads, QString *error = nullptr) const;
	// Atomic (QSaveFile). Keeps only the latest kMaxFinished finished uploads.
	bool save(const QList<QueuedUpload> &uploads, QString *error = nullptr) const;

	QString filePath() const { return m_filePath; }

private:
	QString m_filePath;
};

// Wait before attempt number `attempt` (1 = first retry): 2 s, doubling up to 5 minutes.
// `jitter` (0 to 1) takes off up to a quarter, so clients that failed together spread out.
qint64 retryDelayMs(int attempt, double jitter);

} // namespace videopress
