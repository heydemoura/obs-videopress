// SPDX-FileCopyrightText: 2026 Automattic Inc. and obs-videopress contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <api-error.hpp>
#include <tus-upload.hpp>
#include <upload-queue-store.hpp>

#include <QDateTime>
#include <QElapsedTimer>
#include <QList>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QUrl>

#include <functional>

namespace videopress {
class JetpackSiteClient;
class SettingsStore;
} // namespace videopress

// Where a job came from, and what OBS knew about the recording.
struct UploadSource {
	bool fromRecording = false;
	qint64 durationMs = 0;   // 0 when unknown
	QString resolutionLabel; // e.g. "1080p60"; empty when unknown
};

// Upload queue: one upload at a time, saved to disk after every change so it survives OBS
// closing or crashing. An upload keeps its TUS resume state, so it continues where it
// stopped instead of starting over. Dropped connections and server errors are retried with
// growing waits; anything else fails until the user retries. After an upload it polls
// VideoPress until the video has finished processing.
class UploadController : public QObject {
	Q_OBJECT

public:
	enum class State { Pending, Queued, Uploading, Done, Failed, Cancelled };
	// After Done: VideoPress transcodes the video before it can play everywhere.
	enum class Processing { Unknown, Processing, Ready };

	// What the user is doing that uploads should not get in the way of.
	enum class Pause { None, Streaming, Recording };

	using Source = UploadSource;

	struct Job {
		int id = 0;
		QString path;
		QString title;
		qint64 blogId = 0;
		State state = State::Pending;
		bool selected = false;
		Source source;
		qint64 bytesSent = 0;
		qint64 bytesTotal = 0;
		qint64 modifiedMs = 0;  // of the file, when it was added
		qint64 etaSeconds = -1; // -1 while the transfer rate is not known yet
		QString message;
		QString guid;
		QDateTime uploadedAt;
		Processing processing = Processing::Unknown;
		QUrl posterUrl;
		videopress::TusResumeState resume;
		int attempts = 0;     // failed attempts since the last progress
		qint64 retryAtMs = 0; // a Queued job waits until then; 0 = no wait
	};

	// The service's current upload size limit.
	static constexpr qint64 kMaxUploadBytes = 6LL * 1024 * 1024 * 1024;

	UploadController(videopress::SettingsStore *settings, const QString &queuePath, QObject *parent = nullptr);
	~UploadController() override;

	// Reads the saved queue and continues its uploads. Nothing is written before this.
	void restore();
	// OBS is closing: stops the running upload without failing it, and saves the queue.
	void shutdown();

	// Base for every upload's options (server, chunk size), and the wait before a retry.
	// Tests change them.
	void setUploadDefaults(const videopress::TusUploadOptions &defaults) { m_uploadDefaults = defaults; }
	void setRetryDelay(std::function<qint64(int attempt)> delay) { m_retryDelay = std::move(delay); }

	// start=false leaves the job Pending (and selected) until the user uploads it.
	int add(const QString &path, const QString &title, qint64 blogId, bool start, const Source &source = {});
	void start(int id, qint64 blogId);
	void startSelected(qint64 blogId);
	void cancel(int id);
	void cancelAll();
	void remove(int id);
	void setSelected(int id, bool selected);
	// Stops the running upload too; it continues from its last finished chunk.
	void setPause(Pause pause);
	Pause pause() const { return m_pause; }
	void setSpeedLimit(qint64 bytesPerSecond); // 0 = no limit

	const Job *job(int id) const;
	const QList<Job> &jobs() const { return m_jobs; }

	// Jobs the user can tick for upload: not yet sent, or stopped before finishing.
	static bool isSelectable(const Job &job);

#ifdef OBS_VIDEOPRESS_PREVIEW
	// Design previews only (never in plugin builds): show a job in any state.
	void injectForPreview(Job job)
	{
		job.id = m_nextId++;
		m_jobs.append(job);
		emit jobAdded(job.id);
	}
#endif

signals:
	void jobAdded(int id);
	void jobChanged(int id);
	void jobRemoved(int id);
	void pauseChanged();

private:
	Job *find(int id);
	void changed(int id); // saves the queue and emits jobChanged()
	void persist();
	void fail(Job &job, const QString &message);
	void onUploadFailed(int id, const videopress::ApiError &error);
	void pump();
	void begin(Job &job);
	void finishActive();
	void pollProcessing();

	videopress::SettingsStore *m_settings;
	videopress::UploadQueueStore m_store;
	videopress::TusUploadOptions m_uploadDefaults;
	std::function<qint64(int attempt)> m_retryDelay;
	QNetworkAccessManager m_network;
	QList<Job> m_jobs;
	int m_nextId = 1;
	int m_activeId = 0;
	Pause m_pause = Pause::None;
	bool m_restored = false;
	bool m_shutdown = false;
	QPointer<videopress::TusUpload> m_upload;
	QPointer<videopress::JetpackSiteClient> m_client;

	// Transfer rate of the active upload, for the time-left estimate.
	QElapsedTimer m_rateClock;
	qint64 m_rateStartBytes = 0;

	QTimer m_retryTimer;
	QTimer m_processingPoll;
};
