// SPDX-FileCopyrightText: 2026 Automattic Inc. and obs-videopress contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "jetpack-site-client.hpp"
#include "tus-upload.hpp"

#include <QObject>
#include <QThread>

namespace videopress {

class UploadWorker;

// Runs one TusUpload at a time on its own thread: reading the file, checksums, TLS and the
// site's upload tokens. Use it from the thread that created it; its signals arrive there.
class ThreadedUpload : public QObject {
	Q_OBJECT

public:
	explicit ThreadedUpload(QObject *parent = nullptr);
	~ThreadedUpload() override;

	// Replaces the running upload, if there is one.
	void start(const TusUploadOptions &options, const SiteCredentials &credentials,
		   const TusResumeState &resume = {});
	// Silent, and no signal of the stopped upload arrives after it. The latest
	// resumeStateChanged() is where to continue from.
	void stop();
	// Applies right away, also to the chunk being sent.
	void setMaxBytesPerSecond(qint64 bytesPerSecond);
	// Stops, and waits for the thread to end. Nothing can be started after it.
	void shutdown();

signals:
	// At most every 100 ms.
	void progress(qint64 bytesUploaded, qint64 bytesTotal);
	void resumeStateChanged(const videopress::TusResumeState &state);
	void finished(const videopress::TusUploadResult &result);
	void failed(const videopress::ApiError &error);

private:
	friend class UploadWorker;

	QThread m_thread;
	UploadWorker *m_worker; // lives on m_thread
	int m_run = 0;          // tells a stopped upload's late signals from the current one's
};

} // namespace videopress
