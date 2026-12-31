// SPDX-FileCopyrightText: 2026 Automattic Inc. and obs-videopress contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QSet>
#include <QTest>

// Keeps data/locale/en-US.ini and the texts used in src/ in step: OBS shows the bare key for a
// missing text, and translators should not get texts that are no longer used.
class TestLocale : public QObject {
	Q_OBJECT

private:
	static QByteArray read(const QString &path)
	{
		QFile file(path);
		if (!file.open(QIODevice::ReadOnly))
			qFatal("cannot read %s", qPrintable(path));
		return file.readAll();
	}

	static QStringList sorted(const QSet<QString> &keys)
	{
		QStringList result(keys.begin(), keys.end());
		result.sort();
		return result;
	}

private slots:
	void everyTextExistsAndIsUsed()
	{
		QSet<QString> defined;
		for (const QByteArray &line : read(QStringLiteral(REPO_DIR "/data/locale/en-US.ini")).split('\n')) {
			if (line.trimmed().isEmpty())
				continue;
			static const QRegularExpression format(QStringLiteral(R"re(^([\w.]+)="(.+)"$)re"));
			const QRegularExpressionMatch match = format.match(QString::fromUtf8(line.trimmed()));
			QVERIFY2(match.hasMatch(), line.constData());
			QVERIFY2(!defined.contains(match.captured(1)), line.constData());
			defined.insert(match.captured(1));
		}

		QSet<QString> used;
		const QDir src(QStringLiteral(REPO_DIR "/src"));
		for (const QString &name : src.entryList({QStringLiteral("*.cpp")})) {
			static const QRegularExpression key(QStringLiteral(R"re("(VideoPress\.[\w.]+)")re"));
			auto matches = key.globalMatch(QString::fromUtf8(read(src.filePath(name))));
			while (matches.hasNext())
				used.insert(matches.next().captured(1));
		}
		QVERIFY(!used.isEmpty());
		QCOMPARE(sorted(used - defined), QStringList());
		QCOMPARE(sorted(defined - used), QStringList());
	}
};

QTEST_GUILESS_MAIN(TestLocale)
#include "test-locale.moc"
