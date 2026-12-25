// SPDX-FileCopyrightText: 2026 Automattic Inc. and obs-videopress contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "upload-controller.hpp"

#include "credential-store.hpp"

#include <plugin-support.h>

#include <jetpack-site-client.hpp>
#include <settings-store.hpp>

#include <obs-module.h>

#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRandomGenerator>

#include <algorithm>

using videopress::ApiError;
using videopress::ErrorKind;
using videopress::JetpackSiteClient;
using videopress::QueuedUpload;
using videopress::TusUpload;

namespace {

constexpr int kProcessingPollMs = 20 * 1000;
constexpr qint64 kProcessingPollGiveUpSecs = 3 * 60 * 60;
constexpr qint64 kRateWarmupMs = 3000;
// A lost connection is retried until it is back. A server that keeps failing is not.
constexpr int kMaxServerAttempts = 10;

qint64 modifiedMs(const QFileInfo &info)
{
	return info.lastModified().toMSecsSinceEpoch();
}

// An upload that is running is saved as queued: that is what it is after a restart.
QueuedUpload toStored(const UploadController::Job &job)
{
	using State = UploadController::State;
	QueuedUpload upload;
	switch (job.state) {
	case State::Pending:
		upload.state = QueuedUpload::State::Pending;
		break;
	case State::Queued:
	case State::Uploading:
		upload.state = QueuedUpload::State::Queued;
		break;
	case State::Done:
		upload.state = QueuedUpload::State::Done;
		break;
	case State::Failed:
		upload.state = QueuedUpload::State::Failed;
		break;
	case State::Cancelled:
		upload.state = QueuedUpload::State::Cancelled;
		break;
	}
	upload.path = job.path;
	upload.title = job.title;
	upload.blogId = job.blogId;
	upload.selected = job.selected;
	upload.fromRecording = job.source.fromRecording;
	upload.durationMs = job.source.durationMs;
	upload.resolutionLabel = job.source.resolutionLabel;
	upload.size = job.bytesTotal;
	upload.modifiedMs = job.modifiedMs;
	upload.message = job.message;
	upload.guid = job.guid;
	upload.uploadedAt = job.uploadedAt;
	upload.processing = job.processing == UploadController::Processing::Processing;
	upload.ready = job.processing == UploadController::Processing::Ready;
	upload.posterUrl = job.posterUrl;
	upload.resume = job.resume;
	return upload;
}

UploadController::Job fromStored(const QueuedUpload &upload)
{
	using State = UploadController::State;
	using Processing = UploadController::Processing;
	UploadController::Job job;
	switch (upload.state) {
	case QueuedUpload::State::Pending:
		job.state = State::Pending;
		break;
	case QueuedUpload::State::Queued:
		job.state = State::Queued;
		break;
	case QueuedUpload::State::Done:
		job.state = State::Done;
		if (upload.ready)
			job.processing = Processing::Ready;
		else if (upload.processing)
			job.processing = Processing::Processing;
		break;
	case QueuedUpload::State::Failed:
		job.state = State::Failed;
		break;
	case QueuedUpload::State::Cancelled:
		job.state = State::Cancelled;
		break;
	}
	job.path = upload.path;
	job.title = upload.title;
	job.blogId = upload.blogId;
	job.selected = upload.selected;
	job.source = {upload.fromRecording, upload.durationMs, upload.resolutionLabel};
	job.bytesTotal = upload.size;
	job.bytesSent = job.state == State::Done ? upload.size : upload.resume.offset;
	job.modifiedMs = upload.modifiedMs;
	job.message = upload.message;
	job.guid = upload.guid;
	job.uploadedAt = upload.uploadedAt;
	job.posterUrl = upload.posterUrl;
	job.resume = upload.resume;
	return job;
}

QString describe(const ApiError &error)
{
	if (error.kind == videopress::ErrorKind::Forbidden) {
		switch (error.forbiddenReason) {
		case videopress::ForbiddenReason::VideoPressDisabled:
			return QStringLiteral(
				"VideoPress is turned off on this site (Jetpack → Settings → Performance).");
		case videopress::ForbiddenReason::QuotaExceeded:
			return QStringLiteral("Not enough VideoPress storage left on this site.");
		case videopress::ForbiddenReason::SiteBlocked:
			return QStringLiteral("VideoPress uploads are blocked for this site.");
		case videopress::ForbiddenReason::TrialExpired:
			return QStringLiteral("The VideoPress trial for this site has expired.");
		default:
			break;
		}
	}
	if (error.kind == videopress::ErrorKind::Unauthorized)
		return QStringLiteral("The application password was rejected. Remove the site and add it again.");
	return error.message.isEmpty() ? QStringLiteral("Upload failed (HTTP %1)").arg(error.httpStatus)
				       : error.message;
}

} // namespace

UploadController::UploadController(videopress::SettingsStore *settings, const QString &queuePath, QObject *parent)
	: QObject(parent),
	  m_settings(settings),
	  m_store(queuePath),
	  m_retryDelay([](int attempt) {
		  return videopress::retryDelayMs(attempt, QRandomGenerator::global()->generateDouble());
	  })
{
	m_retryTimer.setSingleShot(true);
	connect(&m_retryTimer, &QTimer::timeout, this, &UploadController::pump);
	m_processingPoll.setInterval(kProcessingPollMs);
	connect(&m_processingPoll, &QTimer::timeout, this, &UploadController::pollProcessing);
}

UploadController::~UploadController()
{
	delete m_upload;
	delete m_client;
}

void UploadController::restore()
{
	if (m_restored)
		return;
	QList<QueuedUpload> uploads;
	QString error;
	if (!m_store.load(&uploads, &error)) {
		// Keep the unreadable file for a look: the next save would replace it.
		obs_log(LOG_WARNING, "could not read the upload queue: %s", error.toUtf8().constData());
		const QString aside = m_store.filePath() + QStringLiteral(".unreadable");
		QFile::remove(aside);
		QFile::rename(m_store.filePath(), aside);
	}
	m_restored = true;

	bool processing = false;
	for (const QueuedUpload &upload : uploads) {
		Job job = fromStored(upload);
		job.id = m_nextId++;
		processing = processing || job.processing == Processing::Processing;
		m_jobs.append(job);
		emit jobAdded(job.id);
	}
	if (processing) {
		m_processingPoll.start();
		pollProcessing();
	}
	pump();
}

void UploadController::shutdown()
{
	m_shutdown = true;
	m_retryTimer.stop();
	m_processingPoll.stop();
	delete m_upload; // silent: the job stays Uploading, which is saved as queued
	delete m_client;
	m_activeId = 0;
	persist();
}

void UploadController::persist()
{
	if (!m_restored)
		return; // the saved queue has not been read yet
	QList<QueuedUpload> uploads;
	uploads.reserve(m_jobs.size());
	for (const Job &job : m_jobs)
		uploads.append(toStored(job));
	QString error;
	if (!m_store.save(uploads, &error))
		obs_log(LOG_WARNING, "could not save the upload queue: %s", error.toUtf8().constData());
}

void UploadController::changed(int id)
{
	persist();
	emit jobChanged(id);
}

void UploadController::fail(Job &job, const QString &message)
{
	job.state = State::Failed;
	job.message = message;
	job.retryAtMs = 0;
	changed(job.id);
}

bool UploadController::isSelectable(const Job &job)
{
	return job.state == State::Pending || job.state == State::Cancelled || job.state == State::Failed;
}

int UploadController::add(const QString &path, const QString &title, qint64 blogId, bool start, const Source &source)
{
	Job job;
	job.id = m_nextId++;
	job.path = path;
	job.title = title;
	job.blogId = blogId;
	job.source = source;
	job.selected = !start; // a new recording is ticked, ready for "Upload"
	const QFileInfo info(path);
	job.bytesTotal = info.size();
	job.modifiedMs = modifiedMs(info);
	m_jobs.append(job);
	persist();
	emit jobAdded(job.id);
	if (start)
		this->start(job.id, blogId);
	return job.id;
}

void UploadController::start(int id, qint64 blogId)
{
	Job *job = find(id);
	if (!job || job->state == State::Uploading || job->state == State::Queued || job->state == State::Done)
		return;
	if (job->blogId != blogId)
		job->resume = {}; // a TUS upload belongs to one blog
	job->blogId = blogId;
	job->selected = false;
	job->message.clear();
	job->etaSeconds = -1;
	job->attempts = 0;
	job->retryAtMs = 0;

	// The user asked for this file as it is now, so an edited file starts over.
	const QFileInfo info(job->path);
	if (info.isFile() && (info.size() != job->bytesTotal || modifiedMs(info) != job->modifiedMs)) {
		job->resume = {};
		job->bytesSent = 0;
		job->bytesTotal = info.size();
		job->modifiedMs = modifiedMs(info);
	}

	if (!info.isFile()) {
		job->state = State::Failed;
		job->message = QStringLiteral("The file is no longer at %1.").arg(info.absolutePath());
	} else if (job->bytesTotal > kMaxUploadBytes) {
		job->state = State::Failed;
		job->message = QStringLiteral("Larger than the 6 GB upload limit. Turn on automatic file splitting in "
					      "Settings → Output → Recording, or lower the bitrate.");
	} else if (!m_settings->site(blogId)) {
		job->state = State::Failed;
		job->message = QStringLiteral("Choose a site first.");
	} else {
		job->state = State::Queued;
	}
	changed(id);
	pump();
}

void UploadController::startSelected(qint64 blogId)
{
	QList<int> ids;
	for (const Job &job : m_jobs) {
		if (job.selected && isSelectable(job))
			ids.append(job.id);
	}
	for (int id : ids)
		start(id, blogId);
}

void UploadController::cancel(int id)
{
	Job *job = find(id);
	if (!job)
		return;
	if (id == m_activeId && m_upload) {
		m_upload->cancel(); // emits failed(Cancelled); handled in begin()
		return;
	}
	if (job->state == State::Queued) {
		job->state = State::Cancelled;
		job->retryAtMs = 0;
		changed(id);
	}
}

void UploadController::cancelAll()
{
	// Queued ones first, so cancelling the active upload does not start the next.
	QList<int> queued;
	for (const Job &job : m_jobs) {
		if (job.state == State::Queued)
			queued.append(job.id);
	}
	for (int id : queued)
		cancel(id);
	if (m_activeId)
		cancel(m_activeId);
}

void UploadController::remove(int id)
{
	if (id == m_activeId)
		cancel(id);
	m_jobs.removeIf([id](const Job &job) { return job.id == id; });
	persist();
	emit jobRemoved(id);
}

void UploadController::setSelected(int id, bool selected)
{
	Job *job = find(id);
	if (!job || !isSelectable(*job) || job->selected == selected)
		return;
	job->selected = selected;
	changed(id);
}

void UploadController::setPause(Pause pause)
{
	if (m_pause == pause)
		return;
	m_pause = pause;
	if (m_pause != Pause::None && m_activeId) {
		delete m_upload; // silent, unlike cancel()
		delete m_client;
		const int id = m_activeId;
		m_activeId = 0;
		if (Job *job = find(id)) {
			job->state = State::Queued;
			job->bytesSent = job->resume.offset;
			changed(id);
		}
	}
	emit pauseChanged();
	pump();
}

void UploadController::setSpeedLimit(qint64 bytesPerSecond)
{
	m_uploadDefaults.maxBytesPerSecond = bytesPerSecond;
	if (m_upload)
		m_upload->setMaxBytesPerSecond(bytesPerSecond);
}

const UploadController::Job *UploadController::job(int id) const
{
	for (const Job &job : m_jobs) {
		if (job.id == id)
			return &job;
	}
	return nullptr;
}

UploadController::Job *UploadController::find(int id)
{
	for (Job &job : m_jobs) {
		if (job.id == id)
			return &job;
	}
	return nullptr;
}

void UploadController::pump()
{
	if (m_activeId || m_pause != Pause::None || m_shutdown)
		return;
	// A job waiting for its retry does not hold up the ones behind it.
	const qint64 now = QDateTime::currentMSecsSinceEpoch();
	qint64 nextRetryMs = 0;
	for (Job &job : m_jobs) {
		if (job.state != State::Queued)
			continue;
		if (job.retryAtMs <= now) {
			begin(job);
			return;
		}
		nextRetryMs = nextRetryMs ? std::min(nextRetryMs, job.retryAtMs) : job.retryAtMs;
	}
	if (nextRetryMs)
		m_retryTimer.start(int(nextRetryMs - now));
}

void UploadController::begin(Job &job)
{
	const videopress::SiteEntry *site = m_settings->site(job.blogId);
	const QString password =
		site ? credential_store::load(credential_store::accountFor(site->siteUrl, site->username)) : QString();
	if (!site || password.isEmpty()) {
		fail(job, QStringLiteral("No saved password for this site. Remove the site and add it again."));
		pump();
		return;
	}
	const QFileInfo info(job.path);
	if (!info.isFile()) {
		fail(job, QStringLiteral("The file is no longer at %1.").arg(info.absolutePath()));
		pump();
		return;
	}
	if (info.size() != job.bytesTotal || modifiedMs(info) != job.modifiedMs) {
		fail(job, QStringLiteral("The file changed after it was queued. Retry to upload the new version."));
		pump();
		return;
	}

	m_activeId = job.id;
	job.state = State::Uploading;
	job.retryAtMs = 0;
	job.etaSeconds = -1;
	m_rateClock.start();
	m_rateStartBytes = job.resume.offset;
	changed(job.id);

	const QByteArray userAgent = QByteArrayLiteral("obs-videopress/") + PLUGIN_VERSION;
	m_client = new JetpackSiteClient(&m_network, {site->siteUrl, site->username, password, site->apiRoot}, this);
	m_client->setUserAgent(userAgent);

	videopress::TusUploadOptions options = m_uploadDefaults;
	options.filePath = job.path;
	options.blogId = job.blogId;
	options.userAgent = userAgent;
	options.extraMetadata = {{"title", job.title}};
	m_upload = new TusUpload(&m_network, options, m_client->tokenProvider(), job.resume, this);

	const int id = job.id;
	connect(m_upload, &TusUpload::progress, this, [this, id](qint64 sent, qint64 total) {
		Job *j = find(id);
		if (!j)
			return;
		j->bytesSent = sent;
		j->bytesTotal = total;
		// Average rate since this upload started; steadier than chunk-to-chunk.
		const qint64 elapsed = m_rateClock.elapsed();
		const qint64 transferred = sent - m_rateStartBytes;
		if (elapsed >= kRateWarmupMs && transferred > 0)
			j->etaSeconds = (total - sent) * elapsed / transferred / 1000;
		emit jobChanged(id);
	});
	connect(m_upload, &TusUpload::resumeStateChanged, this, [this, id](const videopress::TusResumeState &state) {
		if (Job *j = find(id)) {
			if (state.offset > j->resume.offset)
				j->attempts = 0;
			j->resume = state;
			persist();
		}
	});
	connect(m_upload, &TusUpload::finished, this, [this, id](const videopress::TusUploadResult &result) {
		if (Job *j = find(id)) {
			j->state = State::Done;
			j->guid = result.guid;
			j->bytesSent = j->bytesTotal;
			j->uploadedAt = QDateTime::currentDateTime();
			j->processing = Processing::Processing;
			obs_log(LOG_INFO, "uploaded %s as %s", QFileInfo(j->path).fileName().toUtf8().constData(),
				result.guid.toUtf8().constData());
			changed(id);
			if (!m_processingPoll.isActive())
				m_processingPoll.start();
		}
		finishActive();
	});
	connect(m_upload, &TusUpload::failed, this, [this, id](const ApiError &error) {
		onUploadFailed(id, error);
		finishActive();
	});

	m_upload->start();
}

void UploadController::onUploadFailed(int id, const ApiError &error)
{
	Job *job = find(id);
	if (!job)
		return;
	if (error.kind == ErrorKind::Cancelled) {
		job->state = State::Cancelled;
		job->message.clear();
		changed(id);
		return;
	}
	obs_log(LOG_WARNING, "upload of %s failed at %lld of %lld bytes: HTTP %d %s: %s",
		QFileInfo(job->path).fileName().toUtf8().constData(), static_cast<long long>(job->resume.offset),
		static_cast<long long>(job->bytesTotal), error.httpStatus, error.code.toUtf8().constData(),
		error.message.toUtf8().constData());

	++job->attempts;
	if (error.isRetryable() && (error.kind == ErrorKind::Network || job->attempts <= kMaxServerAttempts)) {
		job->state = State::Queued;
		job->bytesSent = job->resume.offset;
		job->retryAtMs = QDateTime::currentMSecsSinceEpoch() + m_retryDelay(job->attempts);
		changed(id);
		return;
	}

	const QString message = describe(error);
	const qint64 blogId = job->blogId;
	fail(*job, message);
	if (error.needsReconnect()) {
		// The rest of this site's queue would be rejected the same way.
		for (Job &other : m_jobs) {
			if (other.state == State::Queued && other.blogId == blogId)
				fail(other, message);
		}
	}
}

void UploadController::finishActive()
{
	m_activeId = 0;
	// Called from TusUpload's own signals: delete the upload and client later.
	if (m_upload)
		m_upload->deleteLater();
	if (m_client)
		m_client->deleteLater();
	m_upload.clear();
	m_client.clear();
	QMetaObject::invokeMethod(this, &UploadController::pump, Qt::QueuedConnection);
}

void UploadController::pollProcessing()
{
	// GET /rest/v1.1/videos/{guid} is public for public videos: "finished" flips once
	// VideoPress has transcoded the upload, and it carries the poster and duration.
	bool waiting = false;
	for (Job &job : m_jobs) {
		if (job.state != State::Done || job.processing != Processing::Processing)
			continue;
		if (job.uploadedAt.secsTo(QDateTime::currentDateTime()) > kProcessingPollGiveUpSecs) {
			job.processing = Processing::Unknown;
			changed(job.id);
			continue;
		}
		waiting = true;

		QNetworkRequest request(
			QUrl(QStringLiteral("https://public-api.wordpress.com/rest/v1.1/videos/%1").arg(job.guid)));
		request.setHeader(QNetworkRequest::UserAgentHeader,
				  QByteArrayLiteral("obs-videopress/") + PLUGIN_VERSION);
		request.setTransferTimeout(15000);
		QNetworkReply *reply = m_network.get(request);
		const int id = job.id;
		connect(reply, &QNetworkReply::finished, this, [this, reply, id] {
			reply->deleteLater();
			Job *j = find(id);
			if (!j || j->processing != Processing::Processing)
				return;
			const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
			if (status == 403 || status == 404) {
				// Private video or site: the public endpoint can't tell us. Stop asking.
				j->processing = Processing::Unknown;
				changed(id);
				return;
			}
			const QJsonObject video = QJsonDocument::fromJson(reply->readAll()).object();
			if (video.isEmpty())
				return; // transient; try again on the next tick
			const QString poster = video.value(QLatin1String("poster")).toString();
			if (!poster.isEmpty() && !video.value(QLatin1String("thumbnail_generating")).toBool())
				j->posterUrl = QUrl(poster);
			if (j->source.durationMs <= 0)
				j->source.durationMs = video.value(QLatin1String("duration")).toInteger();
			if (video.value(QLatin1String("finished")).toBool())
				j->processing = Processing::Ready;
			changed(id);
		});
	}
	if (!waiting)
		m_processingPoll.stop();
}
