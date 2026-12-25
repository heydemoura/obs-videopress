// SPDX-FileCopyrightText: 2026 Automattic Inc. and obs-videopress contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "throttled-buffer.hpp"

#include <algorithm>
#include <cstring>
#include <utility>

namespace videopress {

namespace {
constexpr int kWakeMs = 50;
} // namespace

ThrottledBuffer::ThrottledBuffer(QByteArray data, qint64 bytesPerSecond, QObject *parent)
	: QIODevice(parent),
	  m_data(std::move(data)),
	  m_bytesPerSecond(bytesPerSecond)
{
	m_wake.setSingleShot(true);
	m_wake.setInterval(kWakeMs);
	connect(&m_wake, &QTimer::timeout, this, &QIODevice::readyRead);
	restartClock();
	open(QIODevice::ReadOnly | QIODevice::Unbuffered);
}

void ThrottledBuffer::setRate(qint64 bytesPerSecond)
{
	if (m_bytesPerSecond == bytesPerSecond)
		return;
	m_bytesPerSecond = bytesPerSecond;
	restartClock(); // the new rate counts from here
}

void ThrottledBuffer::restartClock()
{
	m_clockPosition = m_position;
	m_clock.start();
}

bool ThrottledBuffer::reset()
{
	m_position = 0;
	restartClock();
	return true;
}

qint64 ThrottledBuffer::allowance() const
{
	const qint64 remaining = m_data.size() - m_position;
	if (m_bytesPerSecond <= 0)
		return remaining;
	const qint64 earned = m_bytesPerSecond * m_clock.elapsed() / 1000;
	return std::clamp<qint64>(earned - (m_position - m_clockPosition), 0, remaining);
}

qint64 ThrottledBuffer::bytesAvailable() const
{
	return allowance() + QIODevice::bytesAvailable();
}

qint64 ThrottledBuffer::readData(char *data, qint64 maxSize)
{
	if (atEnd())
		return -1;
	const qint64 length = std::min(maxSize, allowance());
	if (length <= 0) {
		if (!m_wake.isActive())
			m_wake.start();
		return 0; // more to come: readyRead() follows
	}
	std::memcpy(data, m_data.constData() + m_position, size_t(length));
	m_position += length;
	return length;
}

} // namespace videopress
