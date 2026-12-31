// SPDX-FileCopyrightText: 2026 Automattic Inc. and obs-videopress contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "details-dialog.hpp"

#include "dock-icons.hpp"

#include <obs-module.h>

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QStyle>
#include <QVBoxLayout>

using videopress::Privacy;

namespace {

QString text(const char *key)
{
	return QString::fromUtf8(obs_module_text(key));
}

// The stylesheet removes the native arrow; this draws the dock's.
class ComboBox : public QComboBox {
public:
	ComboBox(const DockTheme *theme, QWidget *parent) : QComboBox(parent), m_theme(theme) {}

protected:
	void paintEvent(QPaintEvent *event) override
	{
		QComboBox::paintEvent(event);
		QPainter painter(this);
		paintDockIcon(painter, DockIcon::ChevronDown, QRectF(width() - 24, (height() - 16) / 2.0, 16, 16),
			      isEnabled() ? m_theme->text : m_theme->neutral500);
	}

private:
	const DockTheme *m_theme;
};

} // namespace

DetailsDialog::DetailsDialog(const DockTheme *theme, const UploadController::Job &job,
			     const QList<videopress::SiteEntry> &sites, qint64 blogId, QWidget *parent)
	: QDialog(parent),
	  m_title(new QLineEdit(job.title, this)),
	  m_description(new QPlainTextEdit(job.description, this)),
	  m_site(new ComboBox(theme, this)),
	  m_privacy(new ComboBox(theme, this)),
	  m_note(new QLabel(text("VideoPress.Details.PrivateNote"), this)),
	  m_save(nullptr),
	  m_upload(nullptr)
{
	setWindowTitle(text("VideoPress.Details.Title"));
	setAttribute(Qt::WA_DeleteOnClose);
	setMinimumWidth(420);

	m_description->setTabChangesFocus(true);
	m_description->setFixedHeight(96);
	for (const videopress::SiteEntry &site : sites)
		m_site->addItem(QStringLiteral("%1 (%2)").arg(site.name, site.siteUrl.host()), site.blogId);
	m_site->setCurrentIndex(m_site->findData(blogId)); // none if that site was removed
	m_privacy->addItem(text("VideoPress.Privacy.SiteDefault"), int(Privacy::SiteDefault));
	m_privacy->addItem(text("VideoPress.Privacy.Public"), int(Privacy::Public));
	m_privacy->addItem(text("VideoPress.Privacy.Private"), int(Privacy::Private));
	m_privacy->setCurrentIndex(m_privacy->findData(int(job.privacy)));
	// A long site name must not make the dialog wider than the screen.
	m_site->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
	m_site->setMinimumContentsLength(24);
	m_note->setWordWrap(true);
	m_note->setProperty("vpRole", QStringLiteral("hint"));
	for (QComboBox *box : {m_site, m_privacy})
		box->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

	auto *form = new QFormLayout();
	form->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
	form->addRow(text("VideoPress.Details.VideoTitle"), m_title);
	form->addRow(text("VideoPress.Details.Description"), m_description);
	form->addRow(text("VideoPress.Site"), m_site);
	form->addRow(text("VideoPress.Details.Privacy"), m_privacy);
	form->addRow(QString(), m_note);

	auto *buttons = new QDialogButtonBox(this);
	m_save = buttons->addButton(text("VideoPress.Details.Save"), QDialogButtonBox::ActionRole);
	m_upload = buttons->addButton(text("VideoPress.Details.SaveAndUpload"), QDialogButtonBox::ActionRole);
	buttons->addButton(QDialogButtonBox::Cancel);

	auto *layout = new QVBoxLayout(this);
	layout->addLayout(form);
	layout->addWidget(buttons);

	connect(m_title, &QLineEdit::textChanged, this, &DetailsDialog::updateButtons);
	connect(m_site, &QComboBox::activated, this, [this] {
		m_siteChanged = true;
		updateButtons();
	});
	connect(m_privacy, &QComboBox::currentIndexChanged, this, &DetailsDialog::updateButtons);
	connect(m_save, &QPushButton::clicked, this, [this] { save(false); });
	connect(m_upload, &QPushButton::clicked, this, [this] { save(true); });
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

	updateState(job);
	m_title->setFocus();
	m_title->selectAll();
}

void DetailsDialog::updateState(const UploadController::Job &job)
{
	const bool waiting = UploadController::isSelectable(job);
	m_site->setEnabled(waiting);
	if (!waiting) {
		m_siteChanged = false;
		m_site->setCurrentIndex(m_site->findData(job.blogId));
	}
	m_upload->setVisible(waiting);
	(waiting ? m_upload : m_save)->setDefault(true);
	for (QPushButton *button : {m_save, m_upload}) {
		button->setProperty("vpRole", button->isDefault() ? QVariant(QStringLiteral("primary")) : QVariant());
		button->style()->unpolish(button);
		button->style()->polish(button);
	}
	updateButtons();
}

void DetailsDialog::updateButtons()
{
	const bool titled = !m_title->text().trimmed().isEmpty();
	m_save->setEnabled(titled);
	m_upload->setEnabled(titled && m_site->currentIndex() >= 0);
	m_note->setVisible(m_privacy->currentData().toInt() == int(Privacy::Private) && !m_upload->isHidden());
}

void DetailsDialog::save(bool upload)
{
	videopress::VideoDetails details;
	details.title = m_title->text().simplified();
	details.description = m_description->toPlainText().trimmed();
	details.privacy = Privacy(m_privacy->currentData().toInt());
	emit saved(details, m_siteChanged ? m_site->currentData().toLongLong() : 0, upload);
	accept();
}
