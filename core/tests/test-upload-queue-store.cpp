// SPDX-FileCopyrightText: 2026 Automattic Inc. and obs-videopress contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "upload-queue-store.hpp"

#include <QFile>
#include <QTemporaryDir>
#include <QTest>

using namespace videopress;

class TestUploadQueueStore : public QObject {
	Q_OBJECT

private:
	QTemporaryDir m_dir;

	QString path() const { return m_dir.filePath(QStringLiteral("nested/queue.json")); }

private slots:
	void missingFileIsAnEmptyQueue()
	{
		QList<QueuedUpload> uploads{QueuedUpload()};
		QVERIFY(UploadQueueStore(m_dir.filePath(QStringLiteral("absent.json"))).load(&uploads));
		QVERIFY(uploads.isEmpty());
	}

	void roundTripsWithoutTheKeyToken()
	{
		QueuedUpload queued;
		queued.path = QStringLiteral("/videos/take 1.mp4");
		queued.title = QStringLiteral("Weekly update – take 1");
		queued.description = QStringLiteral("Línea 1\nLine 2");
		queued.privacy = Privacy::Private;
		queued.unsentDetails = 6;
		queued.blogId = 42;
		queued.blogChosen = true;
		queued.state = QueuedUpload::State::Queued;
		queued.fromRecording = true;
		queued.durationMs = 61000;
		queued.resolutionLabel = QStringLiteral("1080p60");
		queued.size = 5000000000;
		queued.modifiedMs = 1782000000123;
		queued.resume.uploadUrl = QUrl(QStringLiteral("https://example.com/video-uploads/42/abc"));
		queued.resume.keyToken = QStringLiteral("secret-key-token");
		queued.resume.keyTokenIssuedAtMs = 5;
		queued.resume.offset = 20000000;

		QueuedUpload done;
		done.path = QStringLiteral("/videos/take 2.mp4");
		done.state = QueuedUpload::State::Done;
		done.guid = QStringLiteral("AbCdEf12");
		done.mediaId = 7;
		done.uploadedAt = QDateTime::fromSecsSinceEpoch(1782000000);
		done.processing = true;
		done.posterUrl = QUrl(QStringLiteral("https://example.com/poster.jpg"));

		QString error;
		QVERIFY2(UploadQueueStore(path()).save({queued, done}, &error), qPrintable(error));

		QFile file(path());
		QVERIFY(file.open(QIODevice::ReadOnly));
		QVERIFY(!file.readAll().contains("secret-key-token"));

		QList<QueuedUpload> loaded;
		QVERIFY(UploadQueueStore(path()).load(&loaded));
		QCOMPARE(loaded.size(), 2);
		const QueuedUpload &first = loaded.at(0);
		QCOMPARE(first.path, queued.path);
		QCOMPARE(first.title, queued.title);
		QCOMPARE(first.description, queued.description);
		QCOMPARE(first.privacy, queued.privacy);
		QCOMPARE(first.unsentDetails, queued.unsentDetails);
		QCOMPARE(first.blogId, queued.blogId);
		QCOMPARE(first.blogChosen, true);
		QCOMPARE(first.state, queued.state);
		QCOMPARE(first.fromRecording, true);
		QCOMPARE(first.durationMs, queued.durationMs);
		QCOMPARE(first.resolutionLabel, queued.resolutionLabel);
		QCOMPARE(first.size, queued.size);
		QCOMPARE(first.modifiedMs, queued.modifiedMs);
		QCOMPARE(first.resume.uploadUrl, queued.resume.uploadUrl);
		QCOMPARE(first.resume.offset, queued.resume.offset);
		QVERIFY(first.resume.keyToken.isEmpty());
		QCOMPARE(loaded.at(1).guid, done.guid);
		QCOMPARE(loaded.at(1).mediaId, done.mediaId);
		QCOMPARE(loaded.at(1).privacy, Privacy::SiteDefault);
		QCOMPARE(loaded.at(1).uploadedAt, done.uploadedAt);
		QVERIFY(loaded.at(1).processing);
		QCOMPARE(loaded.at(1).posterUrl, done.posterUrl);
	}

	void keepsOnlyTheLatestFinishedUploads()
	{
		QList<QueuedUpload> uploads;
		QueuedUpload failed;
		failed.path = QStringLiteral("/failed.mp4");
		failed.state = QueuedUpload::State::Failed;
		uploads.append(failed);
		for (int i = 0; i < UploadQueueStore::kMaxFinished + 3; ++i) {
			QueuedUpload done;
			done.path = QStringLiteral("/%1.mp4").arg(i);
			done.state = QueuedUpload::State::Done;
			uploads.append(done);
		}
		QVERIFY(UploadQueueStore(path()).save(uploads));
		QList<QueuedUpload> loaded;
		QVERIFY(UploadQueueStore(path()).load(&loaded));
		QCOMPARE(loaded.size(), UploadQueueStore::kMaxFinished + 1);
		QCOMPARE(loaded.at(0).path, failed.path);
		QCOMPARE(loaded.at(1).path, QStringLiteral("/3.mp4"));
	}

	void reportsAnUnreadableFile()
	{
		QVERIFY(UploadQueueStore(path()).save({}));
		QFile file(path());
		QVERIFY(file.open(QIODevice::WriteOnly));
		file.write("{\"uploads\": [");
		file.close();
		QList<QueuedUpload> loaded;
		QString error;
		QVERIFY(!UploadQueueStore(path()).load(&loaded, &error));
		QVERIFY(!error.isEmpty());
	}

	void retryDelaysGrowUpToFiveMinutes()
	{
		QCOMPARE(retryDelayMs(1, 0), qint64(2000));
		QCOMPARE(retryDelayMs(2, 0), qint64(4000));
		QCOMPARE(retryDelayMs(8, 0), qint64(256000));
		QCOMPARE(retryDelayMs(9, 0), qint64(300000));
		QCOMPARE(retryDelayMs(5000, 0), qint64(300000));
		QCOMPARE(retryDelayMs(1, 1), qint64(1500));
	}
};

QTEST_GUILESS_MAIN(TestUploadQueueStore)
#include "test-upload-queue-store.moc"
