// SPDX-FileCopyrightText: 2026 Automattic Inc. and obs-videopress contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "upload-queue-store.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

#include <algorithm>
#include <utility>

namespace videopress {

namespace {

constexpr qint64 kFirstRetryMs = 2 * 1000;
constexpr qint64 kMaxRetryMs = 5 * 60 * 1000;

using State = QueuedUpload::State;

QString stateToString(State state)
{
	switch (state) {
	case State::Queued:
		return QStringLiteral("queued");
	case State::Done:
		return QStringLiteral("done");
	case State::Failed:
		return QStringLiteral("failed");
	case State::Cancelled:
		return QStringLiteral("cancelled");
	case State::Pending:
		break;
	}
	return QStringLiteral("pending");
}

State stateFromString(const QString &value)
{
	for (State state : {State::Queued, State::Done, State::Failed, State::Cancelled}) {
		if (value == stateToString(state))
			return state;
	}
	return State::Pending; // never start an upload because of an unknown value
}

Privacy privacyFromJson(const QJsonValue &value)
{
	switch (value.toInt(int(Privacy::SiteDefault))) {
	case int(Privacy::Public):
		return Privacy::Public;
	case int(Privacy::Private):
		return Privacy::Private;
	default:
		return Privacy::SiteDefault;
	}
}

QJsonObject toJson(const QueuedUpload &upload)
{
	QJsonObject obj;
	obj.insert(QLatin1String("path"), upload.path);
	obj.insert(QLatin1String("title"), upload.title);
	obj.insert(QLatin1String("blog_id"), upload.blogId);
	if (!upload.description.isEmpty())
		obj.insert(QLatin1String("description"), upload.description);
	if (upload.privacy != Privacy::SiteDefault)
		obj.insert(QLatin1String("privacy"), int(upload.privacy));
	if (upload.unsentDetails)
		obj.insert(QLatin1String("unsent_details"), upload.unsentDetails);
	if (upload.blogChosen)
		obj.insert(QLatin1String("blog_chosen"), true);
	obj.insert(QLatin1String("state"), stateToString(upload.state));
	obj.insert(QLatin1String("selected"), upload.selected);
	obj.insert(QLatin1String("from_recording"), upload.fromRecording);
	obj.insert(QLatin1String("duration_ms"), upload.durationMs);
	obj.insert(QLatin1String("resolution"), upload.resolutionLabel);
	obj.insert(QLatin1String("size"), upload.size);
	obj.insert(QLatin1String("modified_ms"), upload.modifiedMs);
	if (!upload.message.isEmpty())
		obj.insert(QLatin1String("message"), upload.message);
	if (upload.state == State::Done) {
		obj.insert(QLatin1String("guid"), upload.guid);
		obj.insert(QLatin1String("media_id"), upload.mediaId);
		obj.insert(QLatin1String("uploaded_at"), upload.uploadedAt.toUTC().toString(Qt::ISODate));
		obj.insert(QLatin1String("processing"), upload.processing);
		obj.insert(QLatin1String("ready"), upload.ready);
		obj.insert(QLatin1String("poster_url"), upload.posterUrl.toString(QUrl::FullyEncoded));
	} else if (!upload.resume.isEmpty()) {
		QJsonObject resume = upload.resume.toJson();
		resume.remove(QLatin1String("key_token"));
		resume.remove(QLatin1String("key_token_issued_at_ms"));
		obj.insert(QLatin1String("resume"), resume);
	}
	return obj;
}

QueuedUpload fromJson(const QJsonObject &obj)
{
	QueuedUpload upload;
	upload.path = obj.value(QLatin1String("path")).toString();
	upload.title = obj.value(QLatin1String("title")).toString();
	upload.blogId = obj.value(QLatin1String("blog_id")).toInteger();
	upload.blogChosen = obj.value(QLatin1String("blog_chosen")).toBool();
	upload.description = obj.value(QLatin1String("description")).toString();
	upload.privacy = privacyFromJson(obj.value(QLatin1String("privacy")));
	upload.unsentDetails = obj.value(QLatin1String("unsent_details")).toInt();
	upload.state = stateFromString(obj.value(QLatin1String("state")).toString());
	upload.selected = obj.value(QLatin1String("selected")).toBool();
	upload.fromRecording = obj.value(QLatin1String("from_recording")).toBool();
	upload.durationMs = obj.value(QLatin1String("duration_ms")).toInteger();
	upload.resolutionLabel = obj.value(QLatin1String("resolution")).toString();
	upload.size = obj.value(QLatin1String("size")).toInteger();
	upload.modifiedMs = obj.value(QLatin1String("modified_ms")).toInteger();
	upload.message = obj.value(QLatin1String("message")).toString();
	upload.mediaId = obj.value(QLatin1String("media_id")).toInteger();
	upload.guid = obj.value(QLatin1String("guid")).toString();
	upload.uploadedAt =
		QDateTime::fromString(obj.value(QLatin1String("uploaded_at")).toString(), Qt::ISODate).toLocalTime();
	upload.processing = obj.value(QLatin1String("processing")).toBool();
	upload.ready = obj.value(QLatin1String("ready")).toBool();
	upload.posterUrl = QUrl(obj.value(QLatin1String("poster_url")).toString(), QUrl::StrictMode);
	upload.resume = TusResumeState::fromJson(obj.value(QLatin1String("resume")).toObject());
	return upload;
}

} // namespace

UploadQueueStore::UploadQueueStore(QString filePath) : m_filePath(std::move(filePath)) {}

bool UploadQueueStore::load(QList<QueuedUpload> *uploads, QString *error) const
{
	uploads->clear();
	QFile file(m_filePath);
	if (!file.exists())
		return true;
	if (!file.open(QIODevice::ReadOnly)) {
		if (error)
			*error = file.errorString();
		return false;
	}
	QJsonParseError parseError;
	const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parseError);
	if (!doc.isObject()) {
		if (error)
			*error = parseError.errorString();
		return false;
	}
	for (const QJsonValue value : doc.object().value(QLatin1String("uploads")).toArray()) {
		const QueuedUpload upload = fromJson(value.toObject());
		if (!upload.path.isEmpty())
			uploads->append(upload);
	}
	return true;
}

bool UploadQueueStore::save(const QList<QueuedUpload> &uploads, QString *error) const
{
	qsizetype finished = std::count_if(uploads.begin(), uploads.end(),
					   [](const QueuedUpload &upload) { return upload.state == State::Done; });
	QJsonArray items;
	for (const QueuedUpload &upload : uploads) {
		// Oldest first, so the ones over the limit are the first ones found.
		if (upload.state == State::Done && finished-- > kMaxFinished)
			continue;
		items.append(toJson(upload));
	}
	QJsonObject root;
	root.insert(QLatin1String("version"), kSchemaVersion);
	root.insert(QLatin1String("uploads"), items);

	QDir().mkpath(QFileInfo(m_filePath).absolutePath());
	QSaveFile file(m_filePath);
	if (!file.open(QIODevice::WriteOnly)) {
		if (error)
			*error = file.errorString();
		return false;
	}
	file.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
	if (!file.commit()) {
		if (error)
			*error = file.errorString();
		return false;
	}
	return true;
}

qint64 retryDelayMs(int attempt, double jitter)
{
	const int doublings = std::clamp(attempt - 1, 0, 16);
	const qint64 delay = std::min(kFirstRetryMs << doublings, kMaxRetryMs);
	return delay - qint64(double(delay) * 0.25 * std::clamp(jitter, 0.0, 1.0));
}

} // namespace videopress
