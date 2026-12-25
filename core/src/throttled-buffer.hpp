// SPDX-FileCopyrightText: 2026 Automattic Inc. and obs-videopress contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QByteArray>
#include <QElapsedTimer>
#include <QIODevice>
#include <QTimer>

namespace videopress {

// A request body that is handed out at a steady rate, to cap the speed of an upload.
class ThrottledBuffer : public QIODevice {
	Q_OBJECT

public:
	// bytesPerSecond 0 = as fast as it is read.
	ThrottledBuffer(QByteArray data, qint64 bytesPerSecond, QObject *parent = nullptr);

	void setRate(qint64 bytesPerSecond);

	bool isSequential() const override { return true; }
	bool atEnd() const override { return m_position >= m_data.size(); }
	bool reset() override; // Qt rewinds the body when it has to send a request again
	qint64 bytesAvailable() const override;

protected:
	qint64 readData(char *data, qint64 maxSize) override;
	qint64 writeData(const char *, qint64) override { return -1; }

private:
	qint64 allowance() const;
	void restartClock();

	QByteArray m_data;
	qint64 m_bytesPerSecond;
	qint64 m_position = 0;
	qint64 m_clockPosition = 0; // m_position when m_clock started
	QElapsedTimer m_clock;
	QTimer m_wake;
};

} // namespace videopress
