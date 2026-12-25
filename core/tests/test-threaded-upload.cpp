// SPDX-FileCopyrightText: 2026 Automattic Inc. and obs-videopress contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "threaded-upload.hpp"

#include "mock-http-server.hpp"

#include <QElapsedTimer>
#include <QFile>
#include <QSemaphore>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <atomic>
#include <memory>

using namespace videopress;

namespace {
constexpr int kFileSize = 3500;
}

class TestThreadedUpload : public QObject {
	Q_OBJECT

private:
	QTemporaryDir m_dir;
	// The site and the upload service, on a thread of their own so that they answer while the
	// test blocks this one.
	QThread m_serverThread;
	QObject *m_serverContext = nullptr;
	MockHttpServer *m_server = nullptr;
	QUrl m_url;
	QByteArray m_uploaded; // server thread
	std::atomic<int> m_requests{0};
	QSemaphore m_complete;

	MockResponse handle(const MockRequest &request)
	{
		++m_requests;
		if (request.path.contains("upload-jwt"))
			return MockResponse{200, {}, "{\"upload_token\":\"jwt\",\"upload_blog_id\":42}"};
		if (request.header("x-http-method-override").isEmpty()) {
			m_uploaded.clear();
			MockResponse response{201, {}, {}};
			response.withHeader("Location", request.path + "/key")
				.withHeader("x-videopress-upload-key-token", "token");
			return response;
		}
		const bool patch = request.header("x-http-method-override") == "PATCH";
		if (patch)
			m_uploaded.append(request.body);
		MockResponse response{patch ? 204 : 200, {}, {}};
		response.withHeader("Upload-Offset", QByteArray::number(m_uploaded.size()))
			.withHeader("x-videopress-upload-key-token", "token");
		if (m_uploaded.size() == kFileSize) {
			response.withHeader("x-videopress-upload-guid", "AbCd1234");
			m_complete.release();
		}
		return response;
	}

	TusUploadOptions options() const
	{
		TusUploadOptions result;
		result.filePath = m_dir.filePath(QStringLiteral("take.mp4"));
		result.blogId = 42;
		result.apiBase = m_url;
		result.chunkSize = 1000;
		return result;
	}
	SiteCredentials credentials() const { return {m_url, QStringLiteral("admin"), QStringLiteral("secret"), {}}; }

private slots:
	void initTestCase()
	{
		QFile file(m_dir.filePath(QStringLiteral("take.mp4")));
		QVERIFY(file.open(QIODevice::WriteOnly));
		QCOMPARE(file.write(QByteArray(kFileSize, 'v')), qint64(kFileSize));
		file.close();

		m_serverContext = new QObject;
		m_serverContext->moveToThread(&m_serverThread);
		m_serverThread.start();
		bool listening = false;
		QMetaObject::invokeMethod(
			m_serverContext,
			[&] {
				m_server = new MockHttpServer(m_serverContext);
				m_server->setHandler([this](const MockRequest &request) { return handle(request); });
				listening = m_server->listen();
				m_url = m_server->baseUrl();
			},
			Qt::BlockingQueuedConnection);
		QVERIFY(listening);
	}

	void cleanupTestCase()
	{
		m_serverContext->deleteLater();
		m_serverThread.quit();
		m_serverThread.wait();
	}

	void init()
	{
		m_requests = 0;
		while (m_complete.tryAcquire()) {
		}
	}

	void uploadsWhileTheCallingThreadIsBlocked()
	{
		ThreadedUpload upload;
		QSignalSpy finished(&upload, &ThreadedUpload::finished);
		QSignalSpy states(&upload, &ThreadedUpload::resumeStateChanged);
		QThread *signalThread = nullptr;
		connect(
			&upload, &ThreadedUpload::finished, &upload, [&] { signalThread = QThread::currentThread(); },
			Qt::DirectConnection);
		upload.start(options(), credentials());
		// No event loop runs here until the server has the whole file.
		QVERIFY(m_complete.tryAcquire(1, 10000));
		QCOMPARE(finished.size(), 0);

		QTRY_COMPARE(finished.size(), 1);
		QCOMPARE(signalThread, thread());
		QCOMPARE(finished.first().first().value<TusUploadResult>().guid, QStringLiteral("AbCd1234"));
		QCOMPARE(states.last().first().value<TusResumeState>().offset, qint64(kFileSize));
	}

	void isSilentAfterStop()
	{
		ThreadedUpload upload;
		QSignalSpy finished(&upload, &ThreadedUpload::finished);
		QSignalSpy failed(&upload, &ThreadedUpload::failed);
		QSignalSpy states(&upload, &ThreadedUpload::resumeStateChanged);
		upload.start(options(), credentials());
		// The signals are already on their way when it is stopped.
		QVERIFY(m_complete.tryAcquire(1, 10000));
		QThread::msleep(50);
		upload.stop();
		QTest::qWait(100);
		QCOMPARE(states.size(), 0);
		QCOMPARE(finished.size(), 0);
		QCOMPARE(failed.size(), 0);

		upload.start(options(), credentials()); // and it can be used again
		QTRY_COMPARE(finished.size(), 1);
	}

	void limitsHowOftenItReportsProgress()
	{
		ThreadedUpload upload;
		QSignalSpy finished(&upload, &ThreadedUpload::finished);
		QSignalSpy progress(&upload, &ThreadedUpload::progress);
		TusUploadOptions slow = options();
		slow.chunkSize = 100; // 35 chunks, two reports each
		upload.start(slow, credentials());
		QElapsedTimer clock;
		clock.start();
		QTRY_COMPARE(finished.size(), 1);
		QVERIFY(progress.size() <= clock.elapsed() / 100 + 1);
	}

	void shutdownStopsARunningUpload()
	{
		ThreadedUpload upload;
		QSignalSpy finished(&upload, &ThreadedUpload::finished);
		QSignalSpy failed(&upload, &ThreadedUpload::failed);
		TusUploadOptions slow = options();
		slow.maxBytesPerSecond = 100;
		upload.start(slow, credentials());
		QTRY_VERIFY(m_requests >= 2);
		QElapsedTimer clock;
		clock.start();
		upload.shutdown();
		QVERIFY(clock.elapsed() < 2000);
		upload.start(options(), credentials()); // too late: ignored
		upload.stop();
		QTest::qWait(100);
		QCOMPARE(finished.size() + failed.size(), 0);
	}
};

QTEST_GUILESS_MAIN(TestThreadedUpload)
#include "test-threaded-upload.moc"
