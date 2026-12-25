// SPDX-FileCopyrightText: 2026 Automattic Inc. and obs-videopress contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "dock-theme.hpp"
#include "upload-controller.hpp"

#include <settings-store.hpp>
#include <video-details.hpp>

#include <QDialog>

class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;

// Title, description, site and privacy of one video in the list. Not modal: OBS stays usable
// while it is open.
class DetailsDialog : public QDialog {
	Q_OBJECT

public:
	DetailsDialog(const DockTheme *theme, const UploadController::Job &job,
		      const QList<videopress::SiteEntry> &sites, qint64 blogId, QWidget *parent = nullptr);

	// The site is fixed once the upload has started.
	void updateState(const UploadController::Job &job);

signals:
	// blogId is 0 unless the user picked another site.
	void saved(const videopress::VideoDetails &details, qint64 blogId, bool upload);

private:
	void save(bool upload);
	void updateButtons();

	QLineEdit *m_title;
	QPlainTextEdit *m_description;
	QComboBox *m_site;
	QComboBox *m_privacy;
	QLabel *m_note;
	QPushButton *m_save;
	QPushButton *m_upload;
	bool m_siteChanged = false;
};
