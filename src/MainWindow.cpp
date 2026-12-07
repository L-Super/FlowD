#include "MainWindow.h"
#include "ui_MainWindow.h"

#include <QButtonGroup>
#include <QEvent>
#include <QFileInfo>
#include <QKeySequence>
#include <QMessageBox>
#include <QShortcut>
#include <QStandardPaths>
#include <QSystemTrayIcon>

#include "AppConfig.h"
#include "GuiTheme.h"

#include "DownloadListWidget.h"
#include "DownloadTaskController.h"
#include "HelpWidget.h"
#include "NewDownloadDialog.h"
#include "SettingsWidget.h"

#include "utils/AppPaths.h"
#include "version.h"

MainWindow::MainWindow(QWidget* parent) : MainWindow(utils::AppPaths::instance().downloadHistoryPath(), parent) {}

MainWindow::MainWindow(const QString& historyPath, QWidget* parent)
    : QWidget(parent), ui(new Ui::MainWindow), buttonGroup(new QButtonGroup(this)),
      controller(std::make_unique<DownloadTaskController>(historyPath))
{
    ui->setupUi(this);
    setWindowTitle("FlowD " VERSION_STR);
    applySidebarIcons(*this);

    downloadListWidget = new DownloadListWidget(this);
    settingsWidget = new SettingsWidget(this);
    helpWidget = new HelpWidget(this);

    // Add QWidget to the StackedWidget
    ui->stackedWidget->insertWidget(0, downloadListWidget);
    ui->stackedWidget->insertWidget(1, settingsWidget);
    ui->stackedWidget->insertWidget(2, helpWidget);

    ui->stackedWidget->setCurrentIndex(0);

    buttonGroup->setExclusive(true);
    buttonGroup->addButton(ui->downloadListToolButton, 0);
    buttonGroup->addButton(ui->settingsToolButton, 1);
    buttonGroup->addButton(ui->helpToolButton, 2);

    ui->downloadListToolButton->setChecked(true);

    auto isMinimizeSidebar = AppConfig::instance().getBasic<bool>("minimizeSidebar");
    if (isMinimizeSidebar.has_value()) {
        sidebarMinimized = isMinimizeSidebar.value();
    }
    minimizeSidebar(sidebarMinimized);
    refreshNavigationText();
    new QShortcut(QKeySequence::New, this, this, &MainWindow::newDownloadTask);

    connect(buttonGroup, &QButtonGroup::idClicked, this, &MainWindow::toolButtonClicked);
    connect(ui->menuToolButton, &QToolButton::clicked, this, &MainWindow::onToolMenuClicked);
    connect(ui->newDownloadToolButton, &QToolButton::clicked, this, &MainWindow::newDownloadTask);
    connect(downloadListWidget, &DownloadListWidget::newDownloadRequested, this, &MainWindow::newDownloadTask);
    connect(controller.get(), &DownloadTaskController::changed, downloadListWidget, &DownloadListWidget::updateTask);
    connect(controller.get(), &DownloadTaskController::progress, downloadListWidget,
            &DownloadListWidget::updateProgress);
    connect(controller.get(), &DownloadTaskController::removed, downloadListWidget, &DownloadListWidget::removeTask);
    connect(downloadListWidget, &DownloadListWidget::toggleRequested, controller.get(),
            &DownloadTaskController::toggle);
    connect(downloadListWidget, &DownloadListWidget::removeRequested, controller.get(),
            &DownloadTaskController::remove);
    connect(
        controller.get(), &DownloadTaskController::persistenceError, this,
        [this](const QString& error) {
            QMessageBox::warning(this, tr("Download history"), tr("Could not update download history: %1").arg(error));
        },
        Qt::QueuedConnection);
    connect(
        controller.get(), &DownloadTaskController::fileRemovalError, this,
        [this](const QString& error) {
            auto* box = new QMessageBox(QMessageBox::Warning, tr("Remove download"), error, QMessageBox::Ok, this);
            box->setAttribute(Qt::WA_DeleteOnClose);
            box->setWindowModality(Qt::WindowModal);
            box->setTextFormat(Qt::PlainText);
            box->setInformativeText(tr("The download was not removed from the list."));
            box->show();
        },
        Qt::QueuedConnection);
    connect(controller.get(), &DownloadTaskController::completed, this, [this](const DownloadTaskRecord& task) {
        if (!AppConfig::instance().getBasic<bool>("notify_on_finished").value_or(false))
            return;
        const auto path = task.files.isEmpty() ? task.destination : task.files.constFirst();
        const auto filename = QFileInfo(path).fileName();
        if (QSystemTrayIcon::isSystemTrayAvailable() && QSystemTrayIcon::supportsMessages()) {
            if (!trayIcon) {
                trayIcon = new QSystemTrayIcon(windowIcon(), this);
                trayIcon->setToolTip("FlowD");
                connect(trayIcon, &QSystemTrayIcon::messageClicked, this, [this] {
                    if (isMinimized())
                        showNormal();
                    raise();
                    activateWindow();
                });
            }
            trayIcon->show();
            trayIcon->showMessage(tr("Download complete"), filename);
        }
    });
    controller->restore();
}

MainWindow::~MainWindow()
{
    delete ui;
}

void MainWindow::minimizeSidebar(bool minimize)
{
    ui->sidebar->setFixedWidth(minimize ? 65 : 193);
    ui->brandLabel->setVisible(!minimize);
    const auto mode = minimize ? Qt::ToolButtonIconOnly : Qt::ToolButtonTextBesideIcon;
    for (auto* button :
         {ui->downloadListToolButton, ui->settingsToolButton, ui->helpToolButton, ui->newDownloadToolButton}) {
        button->setToolButtonStyle(mode);
        button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }
}

void MainWindow::refreshNavigationText()
{
    for (auto* button :
         {ui->downloadListToolButton, ui->settingsToolButton, ui->helpToolButton, ui->newDownloadToolButton})
        button->setToolTip(button->text());
    ui->menuToolButton->setToolTip(sidebarMinimized ? tr("Expand sidebar") : tr("Collapse sidebar"));
    ui->menuToolButton->setAccessibleName(ui->menuToolButton->toolTip());
    const auto page = ui->stackedWidget->currentIndex();
    ui->pageSubtitle->setVisible(page == 2);
    switch (page) {
    case 1:
        ui->pageTitle->setText(ui->settingsToolButton->text());
        break;
    case 2:
        ui->pageTitle->setText(ui->helpToolButton->text());
        ui->pageSubtitle->setText(tr("Find diagnostic information for your downloads."));
        break;
    default:
        ui->pageTitle->setText(ui->downloadListToolButton->text());
        break;
    }
}

void MainWindow::onToolMenuClicked()
{
    sidebarMinimized = !sidebarMinimized;
    minimizeSidebar(sidebarMinimized);
    refreshNavigationText();
    AppConfig::instance().setBasic<bool>("minimizeSidebar", sidebarMinimized);
}

void MainWindow::toolButtonClicked(int index)
{
    ui->stackedWidget->setCurrentIndex(index);
    refreshNavigationText();
}

void MainWindow::newDownloadTask()
{
    NewDownloadDialog dialog(this);
    while (dialog.exec() == QDialog::Accepted) {
        auto directory = dialog.saveFilePath();
        if (directory.isEmpty()) {
            directory = QString::fromStdString(AppConfig::instance().getBasic<std::string>("save_path").value_or(""));
            if (directory.isEmpty())
                directory = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
        }
        const auto error = controller->add(dialog.downloadUrl(), directory, static_cast<int>(dialog.threadCount()),
                                           dialog.requestHeaders(), dialog.fileName());
        if (error.isEmpty()) {
            toolButtonClicked(0);
            ui->downloadListToolButton->setChecked(true);
            return;
        }
        QMessageBox::warning(&dialog, tr("New download"), error.toHtmlEscaped());
    }
}

void MainWindow::changeEvent(QEvent* event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::LanguageChange) {
        ui->retranslateUi(this);
        refreshNavigationText();
    }
}
