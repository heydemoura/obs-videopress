// SPDX-FileCopyrightText: 2026 Automattic Inc. and obs-videopress contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <auto-remux.hpp>

#include <QTest>

using videopress::AutoRemuxSettings;
using videopress::autoRemuxOutput;

class TestAutoRemux : public QObject {
	Q_OBJECT

private slots:
	void findsTheFileObsWrites_data()
	{
		QTest::addColumn<QString>("path");
		QTest::addColumn<bool>("enabled");
		QTest::addColumn<bool>("customFfmpeg");
		QTest::addColumn<QString>("format");
		QTest::addColumn<QString>("codec");
		QTest::addColumn<QString>("expected");

		QTest::newRow("mkv") << "/v/a.mkv" << true << false << "mkv" << "h264" << "/v/a.mp4";
		QTest::newRow("upper case") << "/v/a.MKV" << true << false << "mkv" << "h264" << "/v/a.mp4";
		QTest::newRow("dots in the name") << "/v/2026-12-25 20.15.00.flv" << true << false << "flv" << "h264"
						  << "/v/2026-12-25 20.15.00.mp4";
		QTest::newRow("mpeg-ts") << "/v/a.ts" << true << false << "mpegts" << "hevc" << "/v/a.mp4";
		QTest::newRow("prores goes in a mov") << "/v/a.mkv" << true << false << "mkv" << "prores" << "/v/a.mov";
		QTest::newRow("remux off") << "/v/a.mkv" << false << false << "mkv" << "h264" << "";
		QTest::newRow("custom ffmpeg output") << "/v/a.mkv" << true << true << "mkv" << "" << "";
		QTest::newRow("fragmented mp4") << "/v/a.mp4" << true << false << "fragmented_mp4" << "h264" << "";
		QTest::newRow("hybrid mp4") << "/v/a.mp4" << true << false << "hybrid_mp4" << "h264" << "";
		QTest::newRow("no file") << "" << true << false << "mkv" << "h264" << "";
	}

	void findsTheFileObsWrites()
	{
		QFETCH(QString, path);
		QFETCH(bool, enabled);
		QFETCH(bool, customFfmpeg);
		QFETCH(QString, format);
		QFETCH(QString, codec);
		QFETCH(QString, expected);
		AutoRemuxSettings settings;
		settings.enabled = enabled;
		settings.customFfmpegOutput = customFfmpeg;
		settings.recordingFormat = format;
		settings.videoCodec = codec;
		QCOMPARE(autoRemuxOutput(path, settings), expected);
	}
};

QTEST_APPLESS_MAIN(TestAutoRemux)
#include "test-auto-remux.moc"
