// SPDX-FileCopyrightText: 2026 Automattic Inc. and obs-videopress contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "throttled-buffer.hpp"

#include <QElapsedTimer>
#include <QTest>

using namespace videopress;

class TestThrottledBuffer : public QObject {
	Q_OBJECT

private:
	static QByteArray drain(ThrottledBuffer &buffer, qint64 forMs = 10000)
	{
		QElapsedTimer clock;
		clock.start();
		QByteArray out;
		while (!buffer.atEnd() && clock.elapsed() < forMs) {
			out += buffer.read(4096);
			QTest::qWait(5);
		}
		return out;
	}

private slots:
	void unlimitedReadsEverythingAtOnce()
	{
		ThrottledBuffer buffer(QByteArray(50000, 'v'), 0);
		QCOMPARE(buffer.read(100000).size(), 50000);
		QVERIFY(buffer.atEnd());
	}

	void keepsToTheRate()
	{
		QByteArray data(20000, Qt::Uninitialized);
		for (qsizetype i = 0; i < data.size(); ++i)
			data[i] = char(i % 251);
		ThrottledBuffer buffer(data, 40000);
		QElapsedTimer clock;
		clock.start();
		QCOMPARE(drain(buffer), data);
		QVERIFY2(clock.elapsed() >= 450, qPrintable(QString::number(clock.elapsed())));
	}

	void aNewRateAppliesHalfway()
	{
		ThrottledBuffer buffer(QByteArray(100000, 'v'), 1000);
		QVERIFY(drain(buffer, 200).size() < 1000);
		buffer.setRate(0);
		drain(buffer);
		QVERIFY(buffer.atEnd());
	}

	void rewinds()
	{
		ThrottledBuffer buffer(QByteArray("video"), 0);
		QCOMPARE(buffer.read(3), QByteArray("vid"));
		QVERIFY(buffer.reset());
		QCOMPARE(buffer.read(10), QByteArray("video"));
	}
};

QTEST_GUILESS_MAIN(TestThrottledBuffer)
#include "test-throttled-buffer.moc"
