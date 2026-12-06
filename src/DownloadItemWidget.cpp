#include "DownloadItemWidget.h"
#include "FileInformationWidget.h"
#include "ui_DownloadItemWidget.h"

#include <QCheckBox>
#include <QDesktopServices>
#include <QEvent>
#include <QFileInfo>
#include <QLocale>
#include <QMessageBox>
#include <QStyle>
#include <QUrl>

#include <algorithm>

namespace {

QString formatDownloadSpeed(double bytesPerSecond)
{
    constexpr auto kibibyte = 1024;
    constexpr auto mebibyte = kibibyte * 1024;
    if (bytesPerSecond >= mebibyte)
        return QString::number(bytesPerSecond / mebibyte, 'f', 2) + " MiB/s";
    if (bytesPerSecond >= kibibyte)
        return QString::number(bytesPerSecond / kibibyte, 'f', 2) + " KiB/s";
    return QString::number(bytesPerSecond, 'f', 2) + " B/s";
}

} // namespace

DownloadItemWidget::DownloadItemWidget(const DownloadTaskRecord& task, QWidget* parent)
    : QWidget(parent), ui(new Ui::DownloadItemWidget)
{
    ui->setupUi(this);
    ui->fileNameLabel->setTextFormat(Qt::PlainText);
    ui->fileNameLabel->installEventFilter(this);
    connect(ui->pauseButton, &QPushButton::clicked, this, [this] { emit toggleRequested(task_.id); });
    connect(ui->deleteButton, &QPushButton::clicked, this, &DownloadItemWidget::confirmRemoval);
    ui->deleteButton->setToolTip(tr("Remove this download from the list"));
    connect(ui->openFileButton, &QPushButton::clicked, this, &DownloadItemWidget::openFile);
    connect(ui->moreInfoButton, &QPushButton::clicked, this, &DownloadItemWidget::showDetails);
    setTask(task);
}

DownloadItemWidget::~DownloadItemWidget()
{
    ui->fileNameLabel->removeEventFilter(this);
    delete ui;
}

void DownloadItemWidget::setTask(const DownloadTaskRecord& task, double speed)
{
    if (task_.destination != task.destination) {
        fileName_ = QFileInfo(task.destination).fileName();
        ui->fileNameLabel->setAccessibleName(fileName_);
        ui->fileNameLabel->setToolTip(QString{"<qt>%1</qt>"}.arg(task.destination.toHtmlEscaped()));
        updateFileName();
    }
    task_ = task;
    speed_ = speed;
    refreshTaskDisplay();
}

void DownloadItemWidget::refreshTaskDisplay()
{
    const auto& task = task_;
    const auto speed = speed_;
    const bool completed = task.state == DownloadTaskState::Completed;
    const bool running = task.state == DownloadTaskState::Running;
    const bool pausing = task.state == DownloadTaskState::Pausing;
    ui->fileBadge->setText(completed ? "✓" : "↓");
    ui->pauseButton->setVisible(!completed);
    ui->pauseButton->setChecked(!running);
    ui->pauseButton->setEnabled(!pausing);
    ui->pauseButton->setText(running ? tr("Pause") : pausing ? tr("Pausing…") :
                            task.state == DownloadTaskState::Failed ? tr("Retry") : tr("Continue"));
    ui->openFileButton->setEnabled(completed && !task.files.isEmpty());
    ui->deleteButton->setEnabled(!running && !pausing);
    const QLocale locale;
    ui->fileSizeLabel->setText(task.total < 0 ? tr("Unknown") : locale.formattedDataSize(task.total));
    ui->remainTimeLabel->setText(tr("—"));
    ui->speedLabel->setText(tr("—"));
    if (running && speed > 0) {
        ui->speedLabel->setText(formatDownloadSpeed(speed));
        if (task.total >= task.received)
            ui->remainTimeLabel->setText(tr("%1 s").arg(locale.toString(static_cast<double>(task.total - task.received) / speed, 'f', 0)));
    }
    updateProgressDisplay(task);
}

void DownloadItemWidget::updateProgressDisplay(const DownloadTaskRecord& task)
{
    const bool completed = task.state == DownloadTaskState::Completed;
    const bool indeterminate = task.state == DownloadTaskState::Running && task.total < 0;
    auto* bar = ui->progressBar;
    bar->setRange(0, indeterminate ? 0 : 100);
    bar->setValue(completed ? 100 : task.total > 0
        ? static_cast<int>(100.0 * static_cast<double>(std::clamp<qint64>(task.received, 0, task.total)) /
                           static_cast<double>(task.total)) : 0);

    QString state;
    QString status;
    switch (task.state) {
    case DownloadTaskState::Running:
        state = "running";
        if (indeterminate)
            status = tr("Downloading…");
        break;
    case DownloadTaskState::Pausing:
        state = "paused";
        status = tr("Pausing…");
        break;
    case DownloadTaskState::Paused:
        state = "paused";
        status = tr("Paused");
        break;
    case DownloadTaskState::Failed:
        state = "failed";
        status = tr("Failed");
        break;
    case DownloadTaskState::Completed:
        state = "completed";
        break;
    }
    if (bar->property("progressState").toString() != state) {
        bar->setProperty("progressState", state);
        // Re-evaluate the theme selector only when the visual state changes.
        bar->style()->unpolish(bar);
        bar->style()->polish(bar);
        bar->update();
    }

    const auto percent = completed || task.total >= 0 ? bar->text() : QString{};
    ui->progressLabel->setText(status.isEmpty() ? percent : percent.isEmpty() ? status : tr("%1 · %2").arg(status, percent));
    const auto toolTip = task.error.isEmpty() ? QString{} : QString{"<qt>%1</qt>"}.arg(task.error.toHtmlEscaped());
    bar->setToolTip(toolTip);
    ui->progressLabel->setToolTip(toolTip);
}

bool DownloadItemWidget::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == ui->fileNameLabel && (event->type() == QEvent::Resize || event->type() == QEvent::FontChange))
        updateFileName();
    return QWidget::eventFilter(watched, event);
}

void DownloadItemWidget::updateFileName()
{
    auto* label = ui->fileNameLabel;
    label->setText(label->fontMetrics().elidedText(fileName_, Qt::ElideMiddle, label->contentsRect().width()));
}

void DownloadItemWidget::openFile()
{
    const auto target = task_.files.size() == 1 ? task_.files.front() : task_.destination;
    if (!QFileInfo::exists(target) || !QDesktopServices::openUrl(QUrl::fromLocalFile(target)))
        QMessageBox::warning(this, tr("Error"), tr("Could not open the downloaded file or folder."));
}

void DownloadItemWidget::confirmRemoval()
{
    auto* box = new QMessageBox(QMessageBox::Question, tr("Remove download"),
                                tr("Remove this download from the list?"), QMessageBox::Ok | QMessageBox::Cancel,
                                window());
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setWindowModality(Qt::WindowModal);
    box->setTextFormat(Qt::PlainText);
    box->setInformativeText(fileName_);
    box->button(QMessageBox::Ok)->setText(tr("Remove"));
    box->setDefaultButton(QMessageBox::Cancel);
    box->setEscapeButton(QMessageBox::Cancel);
    if (task_.state == DownloadTaskState::Completed && !task_.files.isEmpty())
        box->setCheckBox(new QCheckBox(tr("Also permanently delete the downloaded files")));
    connect(box, &QMessageBox::finished, this, [this, box, id = task_.id](int result) {
        if (result == QMessageBox::Ok)
            emit removeRequested(id, box->checkBox() && box->checkBox()->isChecked());
    });
    box->show();
}

void DownloadItemWidget::showDetails()
{
    auto* details = new FileInformationWidget(task_, window());
    details->setAttribute(Qt::WA_DeleteOnClose);
    details->open();
}

void DownloadItemWidget::changeEvent(QEvent* event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::LanguageChange) {
        ui->retranslateUi(this);
        ui->deleteButton->setToolTip(tr("Remove this download from the list"));
        updateFileName();
        refreshTaskDisplay();
    }
}
