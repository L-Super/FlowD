#include "NewDownloadDialog.h"
#include "ui_NewDownloadDialog.h"
#include "AppConfig.h"
#include "core/DownloadService.h"

#include <QClipboard>
#include <QEvent>
#include <QFileDialog>
#include <QLayout>
#include <QStandardPaths>
#include <QUrl>

#include <limits>

NewDownloadDialog::NewDownloadDialog(QWidget* parent) : QDialog(parent), ui(new Ui::NewDownloadDialog)
{
    ui->setupUi(this);

    ui->savePathLineEdit->setPlaceholderText(QStandardPaths::writableLocation(QStandardPaths::DownloadLocation));
    ui->spinThreadCount->setRange(1, std::numeric_limits<int>::max());
    const auto configuredThreads = AppConfig::instance().getBasic<int>("thread_count").value_or(flowd::DownloadOptions{}.workers);
    ui->spinThreadCount->setValue(configuredThreads);

    setFixedWidth(600);

    showAdvanceOption(false);

    const auto text = QApplication::clipboard()->text().trimmed();
    const QUrl clipboardUrl(text, QUrl::StrictMode);
    const auto scheme = clipboardUrl.scheme();
    if (clipboardUrl.isValid() && !clipboardUrl.host().isEmpty() && (scheme == u"http" || scheme == u"https")) {
        ui->urlTextEdit->setPlainText(text);
    }

    connect(ui->selectSavePathButton, &QPushButton::clicked, this, [this] {
        const auto initial = saveFilePath().isEmpty() ? ui->savePathLineEdit->placeholderText() : saveFilePath();
        const auto directory = QFileDialog::getExistingDirectory(this, tr("Select a download folder"), initial);
        if (!directory.isEmpty())
            ui->savePathLineEdit->setText(directory);
    });
    connect(ui->advancedCheckBox, &QCheckBox::toggled, this, &NewDownloadDialog::showAdvanceOption);
    connect(ui->okButton, &QPushButton::clicked, this, [this] {
        accept();
    });
    connect(ui->cancelButton, &QPushButton::clicked, this, [this] {
        reject();
    });
}

void NewDownloadDialog::showAdvanceOption(bool expanded)
{
    if (expanded) {
        // Keep two readable lines plus the editor's document and frame padding.
        for (auto* editor : {ui->plainUserAgent, ui->plainAuthentication, ui->plainReferer, ui->plainCookie}) {
            editor->ensurePolished();
            const auto twoLineHeight = 2 * editor->fontMetrics().lineSpacing() + 24;
            editor->setMinimumHeight(qMax(editor->minimumSizeHint().height(), twoLineHeight));
        }
    }
    ui->advancedWidget->setVisible(expanded);
    layout()->activate();
    if (expanded)
        resize(width(), qMax(height(), layout()->totalMinimumSize().height()));
    else
        adjustSize();
}

NewDownloadDialog::~NewDownloadDialog()
{
    delete ui;
}

QString NewDownloadDialog::downloadUrl()
{
    return ui->urlTextEdit->toPlainText().trimmed();
}

QString NewDownloadDialog::saveFilePath()
{
    return ui->savePathLineEdit->text();
}

unsigned int NewDownloadDialog::threadCount()
{
    return ui->spinThreadCount->value();
}

void NewDownloadDialog::changeEvent(QEvent* event)
{
    QDialog::changeEvent(event);
    if (event->type() == QEvent::LanguageChange)
        ui->retranslateUi(this);
}
