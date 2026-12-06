#include "FileInformationWidget.h"
#include "ui_FileInformationWidget.h"

#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QEvent>
#include <QFileInfo>
#include <QLocale>
#include <QMessageBox>
#include <QUrl>

FileInformationWidget::FileInformationWidget(const DownloadTaskRecord& task, QWidget* parent)
    : QDialog(parent), ui(new Ui::FileInformationWidget), task_(task)
{
    ui->setupUi(this);

    const bool completed = task.state == DownloadTaskState::Completed;
    const bool singleFile = completed && task.files.size() == 1;
    const QFileInfo target(singleFile ? task.files.front() : task.destination);
    const auto path = target.absoluteFilePath();
    const auto folder = !singleFile && task.destinationKind == flowd::DestinationKind::Directory
        ? path : target.absolutePath();

    ui->taskNameEdit->setText(target.fileName());
    ui->savePathEdit->setText(QDir::toNativeSeparators(path));
    refreshStatus();
    ui->urlEdit->setText(task.source);
    // Start with the beginning of each field visible, even when its value needs scrolling.
    for (auto* field : {ui->taskNameEdit, ui->savePathEdit, ui->urlEdit})
        field->setCursorPosition(0);

    ui->btnOpenFolder->setEnabled(QFileInfo(folder).isDir());
    ui->btnOpen->setEnabled(completed && !task.files.isEmpty() && target.exists());

    connect(ui->btnOpenFolder, &QPushButton::clicked, this, [this, folder] {
        if (!QDesktopServices::openUrl(QUrl::fromLocalFile(folder)))
            QMessageBox::warning(this, tr("Error"), tr("Could not open the download folder."));
    });
    connect(ui->btnOpen, &QPushButton::clicked, this, [this, path] {
        if (!QDesktopServices::openUrl(QUrl::fromLocalFile(path)))
            QMessageBox::warning(this, tr("Error"), tr("Could not open the downloaded file or folder."));
    });
    connect(ui->btnCopyLink, &QPushButton::clicked, this, [url = task.source] { QApplication::clipboard()->setText(url); });
    connect(ui->btnClose, &QPushButton::clicked, this, &QDialog::reject);

    // Fit the styled layout before the native dialog is positioned.
    resize(size().expandedTo(sizeHint()));
}

FileInformationWidget::~FileInformationWidget() { delete ui; }

void FileInformationWidget::refreshStatus()
{
    const auto& task = task_;
    QString status;
    switch (task.state) {
    case DownloadTaskState::Running: status = tr("Downloading"); break;
    case DownloadTaskState::Pausing: status = tr("Pausing…"); break;
    case DownloadTaskState::Paused: status = tr("Paused"); break;
    case DownloadTaskState::Failed: status = task.error.isEmpty() ? tr("Failed") : tr("Failed: %1").arg(task.error); break;
    case DownloadTaskState::Completed: status = tr("Completed"); break;
    }

    ui->fileSizeEdit->setText(task.total < 0 ? tr("Unknown") : QLocale().formattedDataSize(task.total));
    ui->statusEdit->setText(status);
    ui->fileSizeEdit->setCursorPosition(0);
    ui->statusEdit->setCursorPosition(0);
}

void FileInformationWidget::changeEvent(QEvent* event)
{
    QDialog::changeEvent(event);
    if (event->type() == QEvent::LanguageChange) {
        ui->retranslateUi(this);
        refreshStatus();
    }
}
