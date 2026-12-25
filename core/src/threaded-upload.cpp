// SPDX-FileCopyrightText: 2026 Automattic Inc. and obs-videopress contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "threaded-upload.hpp"

#include <QNetworkAccessManager>
#include <QTimer>

#include <memory>
#include <utility>

namespace videopress {

namespace {
constexpr int kProgressMs = 100;
} // namespace

// Everything here runs on the upload thread, except the constructor.
class UploadWorker : public QObject {
public:
	explicit UploadWorker(ThreadedUpload *owner) : m_owner(owner) {}

	void start(int run, const TusUploadOptions &options, const SiteCredentials &credentials,
		   const TusResumeState &resume)
	{
		stop();
		m_run = run;
		if (!m_network) {
			m_network = std::make_unique<QNetworkAccessManager>();
			m_progressTimer = std::make_unique<QTimer>();
			m_progressTimer->setSingleShot(true);
			m_progressTimer->setInterval(kProgressMs);
			connect(m_progressTimer.get(), &QTimer::timeout, this, &UploadWorker::sendProgress);
		}
		m_client = std::make_unique<JetpackSiteClient>(m_network.get(), credentials);
		m_client->setUserAgent(options.userAgent);
		m_upload = std::make_unique<TusUpload>(m_network.get(), options, m_client->tokenProvider(), resume);

		// Qt reports progress for every few kilobytes, far more often than anyone can see.
		connect(m_upload.get(), &TusUpload::progress, this, [this](qint64 sent, qint64 total) {
			m_sent = sent;
			m_total = total;
			if (!m_progressTimer->isActive())
				m_progressTimer->start();
		});
		connect(m_upload.get(), &TusUpload::resumeStateChanged, this, [this](const TusResumeState &state) {
			post([state](ThreadedUpload *owner) { emit owner->resumeStateChanged(state); });
		});
		connect(m_upload.get(), &TusUpload::finished, this, [this](const TusUploadResult &result) {
			m_progressTimer->stop();
			post([result](ThreadedUpload *owner) { emit owner->finished(result); });
		});
		connect(m_upload.get(), &TusUpload::failed, this, [this](const ApiError &error) {
			m_progressTimer->stop();
			post([error](ThreadedUpload *owner) { emit owner->failed(error); });
		});
		m_upload->start();
	}

	void stop()
	{
		if (m_progressTimer)
			m_progressTimer->stop();
		m_upload.reset();
		m_client.reset();
	}

	void setMaxBytesPerSecond(qint64 bytesPerSecond)
	{
		if (m_upload)
			m_upload->setMaxBytesPerSecond(bytesPerSecond);
	}

private:
	void sendProgress()
	{
		post([sent = m_sent, total = m_total](ThreadedUpload *owner) { emit owner->progress(sent, total); });
	}

	// Calls `signal` on the owner's thread, unless this upload was stopped by then. The
	// owner outlives this thread, and Qt drops the call if the owner goes first.
	template<typename Signal> void post(Signal signal)
	{
		QMetaObject::invokeMethod(
			m_owner,
			[owner = m_owner, run = m_run, signal = std::move(signal)] {
				if (run == owner->m_run)
					signal(owner);
			},
			Qt::QueuedConnection);
	}

	ThreadedUpload *m_owner;
	int m_run = 0;
	qint64 m_sent = 0;
	qint64 m_total = 0;
	// Destroyed in reverse order: the upload before what it uses.
	std::unique_ptr<QNetworkAccessManager> m_network;
	std::unique_ptr<QTimer> m_progressTimer;
	std::unique_ptr<JetpackSiteClient> m_client;
	std::unique_ptr<TusUpload> m_upload;
};

ThreadedUpload::ThreadedUpload(QObject *parent) : QObject(parent), m_worker(new UploadWorker(this))
{
	m_thread.setObjectName(QStringLiteral("videopress-upload"));
	m_worker->moveToThread(&m_thread);
	connect(&m_thread, &QThread::finished, m_worker, &QObject::deleteLater);
	m_thread.start(QThread::LowPriority); // recording and streaming go first
}

ThreadedUpload::~ThreadedUpload()
{
	shutdown();
}

void ThreadedUpload::start(const TusUploadOptions &options, const SiteCredentials &credentials,
			   const TusResumeState &resume)
{
	const int run = ++m_run;
	if (!m_worker)
		return;
	QMetaObject::invokeMethod(
		m_worker,
		[worker = m_worker, run, options, credentials, resume] {
			worker->start(run, options, credentials, resume);
		},
		Qt::QueuedConnection);
}

void ThreadedUpload::stop()
{
	++m_run;
	if (m_worker)
		QMetaObject::invokeMethod(m_worker, [worker = m_worker] { worker->stop(); }, Qt::QueuedConnection);
}

void ThreadedUpload::setMaxBytesPerSecond(qint64 bytesPerSecond)
{
	if (m_worker)
		QMetaObject::invokeMethod(
			m_worker, [worker = m_worker, bytesPerSecond] { worker->setMaxBytesPerSecond(bytesPerSecond); },
			Qt::QueuedConnection);
}

void ThreadedUpload::shutdown()
{
	if (!m_worker)
		return;
	++m_run;
	m_worker = nullptr; // the thread deletes it as it ends
	m_thread.quit();
	m_thread.wait();
}

} // namespace videopress
