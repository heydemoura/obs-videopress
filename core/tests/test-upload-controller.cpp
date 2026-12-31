// SPDX-FileCopyrightText: 2026 Automattic Inc. and obs-videopress contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "upload-controller.hpp"

#include "credential-store.hpp"
#include "mock-http-server.hpp"

#include <obs-module.h>
#include <settings-store.hpp>

#include <QFile>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <memory>
#include <optional>

using namespace videopress;

// Stand-in for the OS keychain.
namespace credential_store {
bool isPersistent()
{
	return true;
}
bool save(const QString &, const QString &, QString *)
{
	return true;
}
QString load(const QString &)
{
	return QStringLiteral("password");
}
void remove(const QString &) {}
} // namespace credential_store

// The English texts, as OBS loads them. An unknown key comes back as it is.
const char *obs_module_text(const char *key)
{
	static const QHash<QByteArray, QByteArray> texts = [] {
		QHash<QByteArray, QByteArray> result;
		QFile file(QStringLiteral(LOCALE_FILE));
		if (!file.open(QIODevice::ReadOnly))
			qFatal("cannot read %s", LOCALE_FILE);
		for (const QByteArray &line : file.readAll().split('\n')) {
			const qsizetype equals = line.indexOf('=');
			if (equals > 0)
				result.insert(line.left(equals), line.mid(equals + 2, line.size() - equals - 3));
		}
		return result;
	}();
	const auto it = texts.constFind(key);
	return it == texts.constEnd() ? key : it->constData();
}

namespace {

constexpr qint64 kBlogId = 42;
constexpr qint64 kOtherBlogId = 43;

using State = UploadController::State;
using Pause = UploadController::Pause;

} // namespace

// Runs the queue against a fake site (which mints the upload tokens) and a fake upload service.
class TestUploadController : public QObject {
	Q_OBJECT

private:
	std::unique_ptr<QTemporaryDir> m_dir;
	std::unique_ptr<MockHttpServer> m_server;
	std::unique_ptr<SettingsStore> m_settings;
	std::unique_ptr<UploadController> m_queue;

	QHash<QByteArray, QByteArray> m_uploaded; // key -> bytes
	QHash<QByteArray, qint64> m_lengths;
	int m_created = 0;
	std::function<std::optional<MockResponse>(const MockRequest &)> m_intercept;
	QList<QJsonObject> m_updates; // details the site accepted

	MockResponse handle(const MockRequest &request)
	{
		if (m_intercept) {
			if (std::optional<MockResponse> response = m_intercept(request))
				return *response;
		}
		if (request.path.contains("videopress/meta")) {
			m_updates.append(QJsonDocument::fromJson(request.body).object());
			return MockResponse{200, {}, "{\"code\":\"success\"}"};
		}
		if (request.path.contains("upload-jwt")) {
			const qint64 blogId = request.path.startsWith("/other") ? kOtherBlogId : kBlogId;
			return MockResponse{
				200,
				{},
				"{\"upload_token\":\"jwt\",\"upload_blog_id\":" + QByteArray::number(blogId) + "}"};
		}
		const qsizetype slash = request.path.lastIndexOf('/');
		const QByteArray key = request.path.mid(slash + 1);
		if (request.header("x-http-method-override").isEmpty()) {
			const QByteArray created = "key" + QByteArray::number(++m_created);
			m_uploaded.insert(created, {});
			m_lengths.insert(created, request.header("upload-length").toLongLong());
			MockResponse response{201, {}, {}};
			response.withHeader("Location", request.path + '/' + created)
				.withHeader("x-videopress-upload-key-token", "token");
			return response;
		}
		if (!m_uploaded.contains(key))
			return MockResponse{404, {}, {}};
		const bool patch = request.header("x-http-method-override") == "PATCH";
		if (patch) {
			if (request.header("upload-offset").toLongLong() != m_uploaded[key].size())
				return MockResponse{409, {}, {}};
			m_uploaded[key].append(request.body);
		}
		MockResponse response{patch ? 204 : 200, {}, {}};
		response.withHeader("Upload-Offset", QByteArray::number(m_uploaded[key].size()))
			.withHeader("x-videopress-upload-key-token", "token");
		if (m_uploaded[key].size() == m_lengths[key])
			response.withHeader("x-videopress-upload-guid", "guid" + key)
				.withHeader("x-videopress-upload-media-id", "7");
		return response;
	}

	QString queuePath() const { return m_dir->filePath(QStringLiteral("queue.json")); }

	QString writeFile(const QByteArray &contents, const QString &name = QStringLiteral("take.mp4"))
	{
		const QString path = m_dir->filePath(name);
		QFile file(path);
		if (!file.open(QIODevice::WriteOnly) || file.write(contents) != contents.size())
			qFatal("cannot write test file");
		return path;
	}

	// A new OBS session: a new controller that reads the queue the last one left.
	void startSession(bool paused = false)
	{
		m_queue = std::make_unique<UploadController>(m_settings.get(), queuePath());
		TusUploadOptions defaults;
		defaults.apiBase = m_server->baseUrl();
		defaults.chunkSize = 1000;
		defaults.chunkRetryDelaysMs = {};
		m_queue->setUploadDefaults(defaults);
		m_queue->setRetryDelay([](int) { return 20; });
		if (paused)
			m_queue->setPause(Pause::Streaming);
		m_queue->restore();
	}

	State stateOf(int id) const { return m_queue->job(id)->state; }
	const UploadController::Job &only() const { return m_queue->jobs().first(); }

private slots:
	void init()
	{
		m_dir = std::make_unique<QTemporaryDir>();
		m_uploaded.clear();
		m_lengths.clear();
		m_created = 0;
		m_updates.clear();
		m_intercept = nullptr;
		m_server = std::make_unique<MockHttpServer>();
		QVERIFY(m_server->listen());
		m_server->setHandler([this](const MockRequest &request) { return handle(request); });

		m_settings = std::make_unique<SettingsStore>(m_dir->filePath(QStringLiteral("settings.json")));
		SiteEntry site;
		site.siteUrl = m_server->baseUrl();
		site.username = QStringLiteral("admin");
		site.blogId = kBlogId;
		site.apiRoot = m_server->baseUrl().resolved(QUrl(QStringLiteral("/wp-json/")));
		m_settings->upsertSite(site);
		site.blogId = kOtherBlogId;
		site.apiRoot = m_server->baseUrl().resolved(QUrl(QStringLiteral("/other/wp-json/")));
		m_settings->upsertSite(site);
	}

	void cleanup() { m_queue.reset(); }

	void resumesAfterClosingObsMidUpload()
	{
		const QByteArray contents(3500, 'v');
		startSession();
		// OBS closes when the second chunk arrives.
		bool closing = false;
		m_intercept = [&](const MockRequest &request) -> std::optional<MockResponse> {
			if (request.header("upload-offset") == "1000" && !closing) {
				closing = true;
				QMetaObject::invokeMethod(m_queue.get(), &UploadController::shutdown,
							  Qt::QueuedConnection);
				return MockResponse{503, {}, {}};
			}
			return std::nullopt;
		};
		m_queue->add(writeFile(contents), QStringLiteral("Take"), kBlogId, true);
		QTRY_VERIFY(closing);
		QTest::qWait(100);
		QVERIFY(only().guid.isEmpty());
		m_queue.reset();

		startSession();
		QCOMPARE(m_queue->jobs().size(), 1);
		QCOMPARE(only().title, QStringLiteral("Take"));
		QCOMPARE(only().bytesSent, qint64(1000));
		QTRY_COMPARE(only().state, State::Done);
		QCOMPARE(m_created, 1); // continued, not started over
		QCOMPARE(m_uploaded.value("key1"), contents);
		m_queue.reset();

		startSession();
		QCOMPARE(only().state, State::Done);
		QCOMPARE(only().guid, QStringLiteral("guidkey1"));
	}

	void survivesACrash()
	{
		startSession();
		m_intercept = [](const MockRequest &request) -> std::optional<MockResponse> {
			if (request.header("upload-offset") == "2000")
				return MockResponse{503, {}, {}};
			return std::nullopt;
		};
		m_queue->setRetryDelay([](int) { return 60000; });
		const int id = m_queue->add(writeFile(QByteArray(3500, 'v')), QStringLiteral("Take"), kBlogId, true);
		QTRY_COMPARE(m_queue->job(id)->attempts, 1);
		m_queue.reset(); // no shutdown()
		m_intercept = nullptr;

		startSession();
		QCOMPARE(only().bytesSent, qint64(2000));
		QTRY_COMPARE(only().state, State::Done);
		QCOMPARE(m_created, 1);
	}

	void retriesServerErrorsWithoutHoldingUpTheQueue()
	{
		startSession();
		int failures = 0;
		m_intercept = [&](const MockRequest &request) -> std::optional<MockResponse> {
			if (request.header("upload-length") == "10" && failures < 3) {
				++failures;
				return MockResponse{502, {}, {}};
			}
			return std::nullopt;
		};
		const int flaky = m_queue->add(writeFile(QByteArray(10, 'a'), QStringLiteral("a.mp4")),
					       QStringLiteral("A"), kBlogId, true);
		const int fine = m_queue->add(writeFile(QByteArray(20, 'b'), QStringLiteral("b.mp4")),
					      QStringLiteral("B"), kBlogId, true);
		// The second upload finishes while the first is waiting for its turn to retry.
		bool overtaken = false;
		connect(m_queue.get(), &UploadController::jobChanged, this, [&](int id) {
			if (id == fine && stateOf(fine) == State::Done)
				overtaken = stateOf(flaky) == State::Queued && m_queue->job(flaky)->retryAtMs > 0;
		});
		QTRY_COMPARE(stateOf(flaky), State::Done);
		QVERIFY(overtaken);
		QCOMPARE(failures, 3);
	}

	void givesUpOnAServerThatKeepsFailing()
	{
		startSession();
		m_queue->setRetryDelay([](int) { return 0; });
		m_intercept = [](const MockRequest &request) -> std::optional<MockResponse> {
			if (!request.header("upload-length").isEmpty())
				return MockResponse{500, {}, {}};
			return std::nullopt;
		};
		const int id = m_queue->add(writeFile("video"), QStringLiteral("Take"), kBlogId, true);
		QTRY_COMPARE(stateOf(id), State::Failed);
		QCOMPARE(m_queue->job(id)->attempts, 11);
		QVERIFY(!m_queue->job(id)->message.isEmpty());
	}

	void rejectedPasswordFailsOnlyThatSitesQueue()
	{
		startSession(true);
		m_intercept = [](const MockRequest &request) -> std::optional<MockResponse> {
			if (request.path.startsWith("/wp-json"))
				return MockResponse{401, {}, "{\"code\":\"incorrect_password\",\"message\":\"No\"}"};
			return std::nullopt;
		};
		const QString path = writeFile("video");
		const int first = m_queue->add(path, QStringLiteral("1"), kBlogId, true);
		const int second = m_queue->add(path, QStringLiteral("2"), kBlogId, true);
		const int other = m_queue->add(path, QStringLiteral("3"), kOtherBlogId, true);
		m_queue->setPause(Pause::None);
		QTRY_COMPARE(stateOf(other), State::Done);
		QCOMPARE(stateOf(first), State::Failed);
		QCOMPARE(stateOf(second), State::Failed);
	}

	void doesNotMixTwoVersionsOfAFile()
	{
		startSession(true);
		const QString path = writeFile(QByteArray(1500, 'a'));
		m_queue->add(path, QStringLiteral("Take"), kBlogId, true);
		m_queue->shutdown();
		m_queue.reset();
		writeFile(QByteArray(1600, 'b'));

		startSession();
		QCOMPARE(only().state, State::Failed);
		QVERIFY(only().message.contains(QStringLiteral("changed")));
		QCOMPARE(m_created, 0);

		m_queue->start(only().id, kBlogId); // Retry
		QTRY_COMPARE(only().state, State::Done);
		QCOMPARE(m_uploaded.value("key1"), QByteArray(1600, 'b'));
	}

	void reportsADeletedFile()
	{
		startSession(true);
		const QString path = writeFile("video");
		m_queue->add(path, QStringLiteral("Take"), kBlogId, true);
		QVERIFY(QFile::remove(path));
		m_queue->setPause(Pause::None);
		QCOMPARE(only().state, State::Failed);
		QVERIFY(only().message.contains(QStringLiteral("no longer")));
	}

	void neverStartsWhatTheUserDidNotStart()
	{
		startSession();
		const int cancelled =
			m_queue->add(writeFile("one", QStringLiteral("1.mp4")), QStringLiteral("1"), kBlogId, true);
		m_queue->cancel(cancelled);
		m_queue->add(writeFile("two", QStringLiteral("2.mp4")), QStringLiteral("2"), kBlogId, false);
		QTRY_COMPARE(stateOf(cancelled), State::Cancelled);
		m_queue->shutdown();
		m_queue.reset();

		startSession();
		QTest::qWait(100);
		QCOMPARE(m_queue->jobs().at(0).state, State::Cancelled);
		QCOMPARE(m_queue->jobs().at(1).state, State::Pending);
		QVERIFY(m_queue->jobs().at(1).selected);
		QCOMPARE(m_created, 0);
	}

	void pausingStopsTheRunningUpload()
	{
		const QByteArray contents(3500, 'v');
		startSession();
		m_queue->setSpeedLimit(2000); // slow enough to pause halfway through the second chunk
		const int id = m_queue->add(writeFile(contents), QStringLiteral("Take"), kBlogId, true);
		QTRY_VERIFY(m_queue->job(id)->bytesSent > 1000);

		m_queue->setPause(Pause::Recording);
		QCOMPARE(stateOf(id), State::Queued);
		QCOMPARE(m_queue->job(id)->bytesSent, qint64(1000));
		const qsizetype requests = m_server->requests().size();
		QTest::qWait(300);
		QCOMPARE(m_server->requests().size(), requests);

		m_queue->setSpeedLimit(0);
		m_queue->setPause(Pause::None);
		QTRY_COMPARE(stateOf(id), State::Done);
		QCOMPARE(m_created, 1);
		QCOMPARE(m_uploaded.value("key1"), contents);
	}

	void theSpeedLimitAppliesToARunningUpload()
	{
		startSession();
		m_queue->setSpeedLimit(100); // 15 seconds at this speed
		const int id = m_queue->add(writeFile(QByteArray(1500, 'v')), QStringLiteral("Take"), kBlogId, true);
		QTRY_VERIFY(m_queue->job(id)->bytesSent > 0);
		QCOMPARE(stateOf(id), State::Uploading);
		m_queue->setSpeedLimit(0);
		QTRY_COMPARE_WITH_TIMEOUT(stateOf(id), State::Done, 2000);
	}

	void sendsTheDetailsAfterTheUpload()
	{
		startSession();
		const int id = m_queue->add(writeFile("video"), QStringLiteral("Take"), kBlogId, false);
		m_queue->setDetails(id, {QStringLiteral("New title"), QStringLiteral("About it"), Privacy::Private});
		QVERIFY(m_updates.isEmpty());
		// The first attempts come before the site has added the video.
		int early = 0;
		m_intercept = [&](const MockRequest &request) -> std::optional<MockResponse> {
			if (request.path.contains("videopress/meta") && early < 2) {
				++early;
				return MockResponse{500, {}, "{\"code\":\"error\",\"message\":\"Not yet.\"}"};
			}
			return std::nullopt;
		};
		m_queue->start(id, kBlogId);
		QTRY_COMPARE(m_updates.size(), 1);
		QTRY_COMPARE(only().unsentDetails, 0);
		QCOMPARE(early, 2);
		// The title went with the upload.
		const QJsonObject expected{{QStringLiteral("id"), 7},
					   {QStringLiteral("guid"), QStringLiteral("guidkey1")},
					   {QStringLiteral("description"), QStringLiteral("About it")},
					   {QStringLiteral("privacy_setting"), 1}};
		QCOMPARE(m_updates.first(), expected);
		bool titleSent = false;
		for (const MockRequest &request : m_server->requests())
			titleSent = titleSent || request.header("upload-metadata")
							 .contains("title " + QByteArray("New title").toBase64());
		QVERIFY(titleSent);
	}

	void sendsATitleChangedDuringTheUpload()
	{
		startSession();
		m_queue->setSpeedLimit(2000);
		const int id = m_queue->add(writeFile(QByteArray(3500, 'v')), QStringLiteral("Take"), kBlogId, true);
		QTRY_VERIFY(m_queue->job(id)->bytesSent > 1000);
		// The site is fixed by now.
		m_queue->setDetails(id, {QStringLiteral("Better"), {}, Privacy::SiteDefault}, kOtherBlogId);
		m_queue->setSpeedLimit(0);
		QTRY_COMPARE(m_updates.size(), 1);
		QCOMPARE(m_updates.first().value(QStringLiteral("title")).toString(), QStringLiteral("Better"));
		QVERIFY(!m_updates.first().contains(QStringLiteral("privacy_setting")));
		QCOMPARE(only().blogId, kBlogId);
	}

	void editsAnUploadedVideo()
	{
		startSession();
		const int id = m_queue->add(writeFile("video"), QStringLiteral("Take"), kBlogId, true);
		QTRY_COMPARE(stateOf(id), State::Done);
		m_queue->setDetails(id, {QStringLiteral("Take"), {}, Privacy::SiteDefault});
		QTest::qWait(100);
		QVERIFY(m_updates.isEmpty()); // nothing changed

		m_queue->setDetails(id, {QStringLiteral("Take"), {}, Privacy::Private});
		m_queue->setDetails(id, {QStringLiteral("Take"), {}, Privacy::Public}); // while that is on its way
		QTRY_COMPARE(only().unsentDetails, 0);
		QCOMPARE(m_updates.last().value(QStringLiteral("privacy_setting")).toInt(-1), 0);
	}

	void saysWhenAVideoIsNotPrivate()
	{
		startSession();
		m_intercept = [](const MockRequest &request) -> std::optional<MockResponse> {
			if (request.path.contains("videopress/meta"))
				return MockResponse{403, {}, "{\"code\":\"rest_forbidden\",\"message\":\"No.\"}"};
			return std::nullopt;
		};
		const int id = m_queue->add(writeFile("video"), QStringLiteral("Take"), kBlogId, false);
		m_queue->setDetails(id, {QStringLiteral("Take"), {}, Privacy::Private});
		m_queue->start(id, kBlogId);
		QTRY_VERIFY(!only().message.isEmpty());
		QCOMPARE(stateOf(id), State::Done);
		QVERIFY2(only().message.contains(QStringLiteral("not set to private")), qPrintable(only().message));

		m_intercept = nullptr;
		m_queue->retryDetails(id);
		QTRY_COMPARE(only().unsentDetails, 0);
		QVERIFY(only().message.isEmpty());
	}

	void sendsTheDetailsAfterARestart()
	{
		startSession();
		m_queue->setRetryDelay([](int) { return 60000; });
		int attempts = 0;
		m_intercept = [&](const MockRequest &request) -> std::optional<MockResponse> {
			if (!request.path.contains("videopress/meta"))
				return std::nullopt;
			++attempts;
			return MockResponse{503, {}, {}};
		};
		const int id = m_queue->add(writeFile("video"), QStringLiteral("Take"), kBlogId, false);
		m_queue->setDetails(id, {QStringLiteral("Take"), QStringLiteral("About it"), Privacy::Private});
		m_queue->start(id, kBlogId);
		QTRY_COMPARE(only().detailsAttempts, 1);
		m_queue.reset(); // no shutdown()
		m_intercept = nullptr;

		startSession();
		QCOMPARE(only().description, QStringLiteral("About it"));
		QTRY_COMPARE(only().unsentDetails, 0);
		QCOMPARE(m_updates.size(), 1);
		QCOMPARE(m_updates.first().value(QStringLiteral("privacy_setting")).toInt(-1), 1);
	}

	void uploadsToTheSiteChosenForTheVideo()
	{
		startSession();
		const int chosen =
			m_queue->add(writeFile("one", QStringLiteral("1.mp4")), QStringLiteral("1"), kBlogId, false);
		const int other =
			m_queue->add(writeFile("two", QStringLiteral("2.mp4")), QStringLiteral("2"), kBlogId, false);
		m_queue->setDetails(chosen, {QStringLiteral("1"), {}, Privacy::SiteDefault}, kOtherBlogId);
		m_queue->startSelected(kBlogId);
		QTRY_COMPARE(stateOf(other), State::Done);
		QCOMPARE(stateOf(chosen), State::Done);
		QCOMPARE(m_queue->job(chosen)->blogId, kOtherBlogId);
		QCOMPARE(m_queue->job(other)->blogId, kBlogId);
	}

	void setsAnUnreadableQueueAside()
	{
		QFile file(queuePath());
		QVERIFY(file.open(QIODevice::WriteOnly));
		file.write("not json");
		file.close();
		startSession();
		QVERIFY(m_queue->jobs().isEmpty());
		QVERIFY(QFile::exists(queuePath() + QStringLiteral(".unreadable")));
	}
};

QTEST_GUILESS_MAIN(TestUploadController)
#include "test-upload-controller.moc"
