#include "MainWindow.h"
#include "DownloadHistoryStore.h"
#include "DownloadItemWidget.h"
#include "DownloadListWidget.h"
#include "FileInformationWidget.h"
#include "GuiLanguage.h"
#include "GuiTheme.h"
#include "NewDownloadDialog.h"
#include "core/DownloadService.h"
#include "utils/AppConfig.h"
#include "utils/Logger.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDir>
#include <QElapsedTimer>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPixmap>
#include <QProgressBar>
#include <QPushButton>
#include <QResource>
#include <QScrollArea>
#include <QScrollBar>
#include <QSpinBox>
#include <QStyleHints>
#include <QTabWidget>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolButton>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <thread>

namespace {

bool until(const std::function<bool()>& condition, qint64 timeoutMs = 6000)
{
    QElapsedTimer timer;
    timer.start();
    while (!condition()) {
        if (timer.elapsed() > timeoutMs)
            return false;
        QCoreApplication::processEvents();
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return true;
}

int fail(const char* message)
{
    std::fprintf(stderr, "%s\n", message);
    return 1;
}

QPushButton* action(QListWidget* list, int row, const char* name)
{
    auto* widget = list->itemWidget(list->item(row));
    return widget ? widget->findChild<QPushButton*>(name) : nullptr;
}

bool confirmRemoval(QListWidget* list, int row, bool canDeleteFiles, bool deleteFiles, QMessageBox::StandardButton result)
{
    auto* button = action(list, row, "deleteButton");
    if (!button || !button->isEnabled())
        return false;
    button->click();
    auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
    if (!box || box->windowTitle() != "Remove download" || box->defaultButton() != box->button(QMessageBox::Cancel))
        return false;
    auto* checkbox = box->checkBox();
    if (canDeleteFiles != (checkbox != nullptr) || (checkbox && checkbox->isChecked()))
        return false;
    if (checkbox)
        checkbox->setChecked(deleteFiles);
    box->button(result)->click();
    QCoreApplication::processEvents();
    return true;
}

bool checkProgressDisplay()
{
    DownloadTaskRecord task;
    task.destination = "download.bin";
    task.state = DownloadTaskState::Running;
    task.total = 100;
    DownloadItemWidget card(task);
    card.resize(600, card.minimumHeight());
    card.show();
    QCoreApplication::processEvents();

    auto* bar = card.findChild<QProgressBar*>("progressBar");
    const auto* label = card.findChild<QLabel*>("progressLabel");
    if (!bar || !label || !label->isVisible() || bar->isTextVisible() || bar->height() >= label->height() ||
        bar->geometry().intersects(label->geometry()) || label->text() != "0%")
        return false;

    const auto trackColor = [](QProgressBar& progress, int quarter) {
        const auto image = progress.grab().toImage();
        return image.pixelColor(quarter * image.width() / 4, image.height() / 2);
    };
    const auto empty = trackColor(*bar, 1);
    task.received = 50;
    card.setTask(task);
    const auto running = trackColor(*bar, 1);
    if (label->text() != "50%" || running == empty || trackColor(*bar, 3) != empty)
        return false;

    task.state = DownloadTaskState::Paused;
    card.setTask(task);
    const auto paused = trackColor(*bar, 1);
    if (!label->text().contains("Paused") || !label->text().contains("50%") || paused == running || paused == empty)
        return false;

    task.state = DownloadTaskState::Failed;
    task.error = "Network error";
    card.setTask(task);
    const auto failed = trackColor(*bar, 1);
    if (!label->text().contains("Failed") || !label->toolTip().contains(task.error) || failed == paused || failed == empty)
        return false;

    task.state = DownloadTaskState::Completed;
    task.error.clear();
    card.setTask(task);
    const auto completed = trackColor(*bar, 3);
    if (label->text() != "100%" || completed == running || completed == failed || completed == empty)
        return false;

    task.state = DownloadTaskState::Running;
    task.total = -1;
    card.setTask(task);
    return bar->minimum() == 0 && bar->maximum() == 0 && label->text() == "Downloading…";
}

bool seedHistory(const QString& path, const QString& completedFile, const QString& pendingFile,
                 const QString& pendingSource)
{
    DownloadHistoryStore history(path);
    DownloadTaskRecord completed;
    completed.id = "test-completed";
    completed.protocol = "http";
    completed.source = "https://example.com/completed.bin";
    completed.destination = completedFile;
    completed.state = DownloadTaskState::Completed;
    completed.total = 6;
    completed.files = {completedFile};

    DownloadTaskRecord pending;
    pending.id = "test-pending";
    pending.protocol = "http";
    pending.source = pendingSource;
    pending.destination = pendingFile;
    pending.state = DownloadTaskState::Paused;
    pending.total = qint64{5} * 1024 * flowd::MiB;
    return history.store(completed) && history.store(pending);
}

bool checksClipboardBeforePrefilling()
{
    const QString https = "HTTPS://example.com/下载?signature=a%2Fb&name=test";
    const QString http = "http://127.0.0.1:12345/download";
    auto* clipboard = QApplication::clipboard();
    const auto prefill = [clipboard](const QString& text) {
        clipboard->setText(text);
        NewDownloadDialog dialog;
        return dialog.downloadUrl();
    };

    if (prefill(" \r\n" + https + "\t ") != https || prefill(http) != http)
        return false;

    for (const QString& text : {QString{}, QString{"plain clipboard text"}, QString{"http:///no-host"},
                                QString{"https://example.com/a b"}, QString{"https://example.com/%zz"},
                                QString{"file:///tmp/test.bin"}, QString{"ftp://example.com/test.bin"},
                                QString{"magnet:?xt=urn:btih:abcdef"}, "Download: " + https, https + '\n' + http}) {
        if (!prefill(text).isEmpty())
            return false;
    }
    clipboard->clear();
    return true;
}

bool checksAdvancedDownloadLayout()
{
    NewDownloadDialog dialog;
    auto* toggle = dialog.findChild<QCheckBox*>("advancedCheckBox");
    auto* advanced = dialog.findChild<QWidget*>("advancedWidget");
    auto* url = dialog.findChild<QPlainTextEdit*>("urlTextEdit");
    if (!toggle || !advanced || !url)
        return false;

    url->setPlainText("https://example.com/archive.zip");
    dialog.show();
    QApplication::processEvents();
    const auto collapsedHeight = dialog.height();
    const auto urlHeight = url->height();
    if (advanced->isVisible())
        return false;

    toggle->click();
    QApplication::processEvents();
    if (!advanced->isVisible() || dialog.height() <= collapsedHeight || url->height() < urlHeight)
        return false;

    const auto editors = advanced->findChildren<QPlainTextEdit*>();
    if (editors.size() != 3 || advanced->findChild<QPlainTextEdit*>("plainAuthentication"))
        return false;
    for (auto* editor : editors) {
        editor->setPlainText(QString("abcdef0123456789").repeated(160));
        auto* bar = editor->verticalScrollBar();
        QApplication::processEvents();
        if (!editor->isVisible() || editor->viewport()->height() < 2 * editor->fontMetrics().lineSpacing() ||
            !bar->isVisible() || bar->maximum() <= bar->minimum() || bar->height() < 24) {
            std::fprintf(stderr, "Advanced editor did not have enough room: %s\n", qPrintable(editor->objectName()));
            return false;
        }
        bar->setValue(bar->maximum());
        if (bar->value() == bar->minimum())
            return false;
    }
    const auto firstValue = editors.front()->toPlainText();
    toggle->click();
    QApplication::processEvents();
    if (advanced->isVisible() || dialog.height() != collapsedHeight)
        return false;
    toggle->click();
    QApplication::processEvents();
    return advanced->isVisible() && editors.front()->toPlainText() == firstValue &&
           dialog.downloadUrl() == u"https://example.com/archive.zip";
}

bool checkTaskDetails(QListWidget* list, int row, const QString& path, const QString& source, const QString& status,
                      bool canOpen)
{
    auto* more = action(list, row, "moreInfoButton");
    if (!more || more->isCheckable())
        return false;
    more->click();
    QPointer details = qobject_cast<FileInformationWidget*>(QApplication::activeModalWidget());
    if (!details || !details->isVisible() || details->windowType() != Qt::Dialog ||
        details->windowTitle() != "Task Details")
        return false;
    QCoreApplication::processEvents();

    const auto matchesField = [&](const char* name, const QString& value) {
        const auto* field = details->findChild<QLineEdit*>(name);
        return field && field->isVisible() && field->isReadOnly() && field->text() == value;
    };
    auto* open = details->findChild<QPushButton*>("btnOpen");
    auto* folder = details->findChild<QPushButton*>("btnOpenFolder");
    auto* copy = details->findChild<QPushButton*>("btnCopyLink");
    auto* close = details->findChild<QPushButton*>("btnClose");
    if (!matchesField("taskNameEdit", QFileInfo(path).fileName()) ||
        !matchesField("savePathEdit", QDir::toNativeSeparators(path)) || !matchesField("statusEdit", status) ||
        !matchesField("urlEdit", source) || !open || open->isEnabled() != canOpen || !folder || !folder->isEnabled() ||
        !copy || !close || !details->rect().contains(QRect(close->mapTo(details.data(), QPoint{}), close->size())))
        return false;
    // A long URL must remain copyable without widening the window to fit the entire text.
    const auto* urlField = details->findChild<QLineEdit*>("urlEdit");
    if (source.size() > 1000 && details->width() >= urlField->fontMetrics().horizontalAdvance(source))
        return false;
    copy->click();
    const bool copied = QApplication::clipboard()->text() == source;
    QApplication::clipboard()->clear();
    close->click();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    return copied && details.isNull();
}

bool addThroughDialog(MainWindow& window, const QString& source, const QString& directory,
                      bool customHeaders = false, const QString& fileName = {})
{
    bool failed = false;
    QTimer watchdog;
    QObject::connect(&watchdog, &QTimer::timeout, &window, [&] {
        if (auto* modal = qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
            failed = true;
            if (auto* message = qobject_cast<QMessageBox*>(modal))
                std::fprintf(stderr, "Unexpected dialog: %s\n", qPrintable(message->text()));
            modal->reject();
        }
    });
    watchdog.start(1000);
    QTimer::singleShot(0, &window, [source, directory, customHeaders, fileName] {
        auto* dialog = QApplication::activeModalWidget();
        dialog->findChild<QPlainTextEdit*>("urlTextEdit")->setPlainText(source);
        dialog->findChild<QLineEdit*>("savePathLineEdit")->setText(directory);
        dialog->findChild<QLineEdit*>("fileNameLineEdit")->setText(fileName);
        dialog->findChild<QSpinBox*>("spinThreadCount")->setValue(1);
        if (customHeaders) {
            dialog->findChild<QCheckBox*>("advancedCheckBox")->setChecked(true);
            dialog->findChild<QPlainTextEdit*>("plainUserAgent")->setPlainText("FlowD-Task-Test/1");
            dialog->findChild<QPlainTextEdit*>("plainReferer")->setPlainText("https://example.test/downloads");
            dialog->findChild<QPlainTextEdit*>("plainCookie")->setPlainText("session=test-value");
        }
        dialog->findChild<QPushButton*>("okButton")->click();
    });
    window.findChild<QToolButton*>("newDownloadToolButton")->click();
    return !failed;
}

bool checksTimedOutDownload(const QTemporaryDir& folder, const QTemporaryDir& appData)
{
    QTcpServer server;
    if (!server.listen(QHostAddress::LocalHost))
        return false;
    constexpr auto truncated = flowd::MiB * 97 / 100;
    int streamRequests = 0;
    QObject::connect(&server, &QTcpServer::newConnection, &server, [&] {
        auto* socket = server.nextPendingConnection();
        QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        QObject::connect(socket, &QTcpSocket::readyRead, &server, [&, socket] {
            if (!socket->peek(socket->bytesAvailable()).contains("\r\n\r\n"))
                return;
            const auto request = socket->readAll().toLower();
            socket->write("HTTP/1.1 200 OK\r\nContent-Length: 1048576\r\n\r\n");
            if (request.contains("\r\nrange:")) {
                socket->disconnectFromHost();
                return;
            }
            ++streamRequests;
            socket->write(QByteArray(truncated, 'x'));
            // Deliberately keep the connection open without supplying the missing bytes.
        });
    });

    const auto logPath = appData.filePath("flowd-gui-test.log");
    Log::instance("flowd-gui-test", QFile::encodeName(logPath).toStdString());
    Log::setLevel(1);
    MainWindow window(folder.filePath("timeout-history.db"));
    window.show();
    window.findChild<QToolButton*>("helpToolButton")->click();
    const auto* openLogs = window.findChild<QPushButton*>("openLogFolderButton");
    if (!openLogs || !openLogs->isVisible())
        return false;

    const auto source = QString{"http://127.0.0.1:%1/timeout.bin?token=secret-marker"}.arg(server.serverPort());
    const auto output = folder.filePath("timeout.bin");
    auto* active = window.findChild<QListWidget*>("downloadingListWidget");
    if (!addThroughDialog(window, source, folder.path()) || !until([&] {
            const auto* retry = active->count() == 1 ? action(active, 0, "pauseButton") : nullptr;
            return retry && retry->text() == "Retry";
        }, 40'000)) {
        std::fprintf(stderr, "Timed-out task did not show Retry\n");
        return false;
    }
    if (streamRequests != 1 || QFile::exists(output) || QFile::exists(output + ".flowd.part")) {
        std::fprintf(stderr, "Unexpected request count (%d) or leftover output after timeout\n", streamRequests);
        return false;
    }

    const auto reason = QString{"HTTP transfer timed out after receiving %1 of 1048576 bytes in the response"}
                            .arg(truncated);
    // Check the failure reason on the row; the general Task Details behavior is tested separately.
    const auto* progress = active->itemWidget(active->item(0))->findChild<QLabel*>("progressLabel");
    if (!progress || !progress->toolTip().contains(reason)) {
        std::fprintf(stderr, "Timed-out task did not display the byte counts in its failure tooltip\n");
        return false;
    }
    spdlog::default_logger()->flush();
    QFile log(logPath);
    if (!log.open(QIODevice::ReadOnly)) {
        std::fprintf(stderr, "Could not open GUI test log: %s\n", qPrintable(log.errorString()));
        return false;
    }
    const auto text = log.readAll();
    const bool logged = text.contains("GUI attempt started") && text.contains("HTTP mode=stream") &&
        text.contains("HTTP stream timed out: status=200 http2=false") &&
        text.contains("body_bytes=" + QByteArray::number(truncated) + " content_length=1048576") &&
        text.contains("GUI failed: error=timeout received_bytes=" + QByteArray::number(truncated) +
                      " total_bytes=1048576 checkpointed_bytes=0");
    if (!logged)
        std::fprintf(stderr, "GUI log did not contain the complete timeout diagnostics\n");
    return logged && !text.contains("127.0.0.1") && !text.contains("secret-marker") && !text.contains("timeout.bin");
}

bool checksWorkspaceLayout(const QTemporaryDir& folder)
{
    const auto layoutFailure = [](const char* stage) {
        std::fprintf(stderr, "Workspace layout check failed: %s\n", stage);
        return false;
    };
    MainWindow window(folder.filePath("workspace-layout.db"));
    window.resize(800, 430);
    window.show();
    auto* page = window.findChild<DownloadListWidget*>();
    auto* emptyButton = window.findChild<QPushButton*>("emptyNewButton");
    auto* tabs = window.findChild<QTabWidget*>("tabWidget");
    auto* completedEmpty = window.findChild<QFrame*>("CompletedEmptyPage");
    auto* activeList = window.findChild<QListWidget*>("downloadingListWidget");
    auto* scroll = window.findChild<QScrollArea*>("settingsScroll");
    auto* heading = window.findChild<QLabel*>("pageTitle");
    auto* subtitle = window.findChild<QLabel*>("pageSubtitle");
    if (!page || !emptyButton || !tabs || !completedEmpty || !activeList || !scroll || !heading || !subtitle)
        return layoutFailure("workspace controls");
    QApplication::processEvents();
    if (!emptyButton->isVisible() || activeList->isVisible() || heading->text() != u"Downloads" || subtitle->isVisible())
        return layoutFailure("initial empty state");

    // The empty-state action must launch the normal download dialog.
    bool opened = false;
    bool hasDialogSubtitle = false;
    QTimer::singleShot(0, &window, [&] {
        if (auto* dialog = qobject_cast<NewDownloadDialog*>(QApplication::activeModalWidget())) {
            opened = true;
            hasDialogSubtitle = dialog->findChild<QLabel*>("dialogSubtitle") != nullptr;
            dialog->reject();
        }
    });
    emptyButton->click();
    if (!opened)
        return layoutFailure("empty-state download action");
    if (hasDialogSubtitle)
        return layoutFailure("new download subtitle");
    tabs->setCurrentIndex(1);
    if (!completedEmpty->isVisible())
        return layoutFailure("completed empty state");
    tabs->setCurrentIndex(0);

    DownloadTaskRecord task;
    task.id = "layout-test";
    task.destination = folder.filePath("Sample archive.zip");
    task.state = DownloadTaskState::Running;
    task.total = 8 * flowd::MiB;
    task.received = 3 * flowd::MiB;
    page->updateTask(task);
    page->updateProgress(task, 2 * flowd::MiB);
    if (!activeList->isVisible() || emptyButton->isVisible())
        return layoutFailure("populated list");
    window.findChild<QToolButton*>("settingsToolButton")->click();
    QApplication::processEvents();
    if (heading->text() != u"Settings" || !scroll->isVisible() || scroll->horizontalScrollBar()->maximum() != 0 ||
        scroll->verticalScrollBar()->maximum() == 0 || subtitle->isVisible())
        return layoutFailure("settings scroll range");
    scroll->verticalScrollBar()->setValue(scroll->verticalScrollBar()->maximum());
    auto* loginStartup = window.findChild<QCheckBox*>("autoStartupCheckBox");
    if (!loginStartup || !scroll->viewport()->rect().contains(
            loginStartup->mapTo(scroll->viewport(), loginStartup->rect().center())))
        return layoutFailure("last settings control");

    auto* basicTab = window.findChild<QPushButton*>("basicTabButton");
    auto* advancedTab = window.findChild<QPushButton*>("advanceTabButton");
    advancedTab->click();
    QApplication::processEvents();
    const auto* advancedScroll = window.findChild<QScrollArea*>("advancedSettingsScroll");
    const auto* agentEdit = window.findChild<QLineEdit*>("userAgentLineEdit");
    if (!advancedScroll || !advancedScroll->isVisible() || advancedScroll->verticalScrollBar()->maximum() ||
        advancedScroll->horizontalScrollBar()->maximum() || !agentEdit || !agentEdit->isVisible())
        return layoutFailure("independent advanced settings layout");
    basicTab->click();
    if (!applyGuiLanguage("zh-CN"))
        return layoutFailure("Chinese translation");
    QApplication::processEvents();
    const bool localizedLayout = heading->text() == u"设置" && scroll->horizontalScrollBar()->maximum() == 0;
    applyGuiLanguage(savedGuiLanguage());
    QApplication::processEvents();
    if (!localizedLayout)
        return layoutFailure("localized settings layout");

    window.findChild<QToolButton*>("helpToolButton")->click();
    const auto* projectLink = window.findChild<QLabel*>("projectLink");
    if (!projectLink || !projectLink->isVisible() || !projectLink->openExternalLinks() ||
        !projectLink->text().contains("https://github.com/L-Super/FlowD"))
        return layoutFailure("project link");
    if (!subtitle->isVisible() || subtitle->text().isEmpty())
        return layoutFailure("help subtitle");
    page->removeTask(task.id);
    window.findChild<QToolButton*>("downloadListToolButton")->click();
    return emptyButton->isVisible() && !activeList->isVisible() && !subtitle->isVisible();
}

bool checksPreferences(const QTemporaryDir& folder, const QTemporaryDir& appData)
{
    const auto preferenceFailure = [](const char* stage) {
        std::fprintf(stderr, "Preferences check failed: %s\n", stage);
        return false;
    };
    auto& config = AppConfig::instance();
    if (savedGuiLanguage() != u"system")
        return preferenceFailure("default language preference");
    config.setBasic("language", "en");
    if (!applyGuiLanguage(savedGuiLanguage()))
        return preferenceFailure("apply saved language preference");
    config.setBasic("style", static_cast<int>(GuiTheme::Light));
    applySavedGuiTheme();

    const auto history = folder.filePath("preferences-test.db");
    {
        MainWindow window(history);
        window.show();
        auto* settings = window.findChild<QToolButton*>("settingsToolButton");
        auto* language = window.findChild<QComboBox*>("languageComboBox");
        auto* theme = window.findChild<QComboBox*>("styleComboBox");
        auto* tabs = window.findChild<QTabWidget*>("tabWidget");
        if (!settings || !language || !theme || !tabs || language->count() != 3 || theme->count() != 3 ||
            language->currentData().toString() != u"en" || settings->text() != u"Settings")
            return preferenceFailure("settings controls");
        settings->click();
        tabs->setCurrentIndex(1);
        const auto title = window.windowTitle();
        const auto lightIcon = settings->icon().cacheKey();
        const auto lightColor = QApplication::palette().color(QPalette::Window);
        if (lightColor != QColor("#fcfcfd") ||
            QApplication::palette().color(QPalette::Highlight) != QColor("#34363b"))
            return preferenceFailure("porcelain graphite light palette");

        DownloadTaskRecord task;
        task.id = "preferences-fixture";
        task.destination = folder.filePath("keep-name.bin");
        task.state = DownloadTaskState::Running;
        task.received = 256;
        task.total = 1024;
        DownloadItemWidget card(task, &window);
        card.setTask(task, 512);
        FileInformationWidget details(task, &window);
        if (details.size().expandedTo(details.minimumSizeHint()) != details.size())
            return preferenceFailure("initial task details size");
        NewDownloadDialog dialog(&window);
        auto* url = dialog.findChild<QPlainTextEdit*>("urlTextEdit");
        auto* pause = card.findChild<QPushButton*>("pauseButton");
        auto* speed = card.findChild<QLabel*>("speedLabel");
        auto* status = details.findChild<QLineEdit*>("statusEdit");
        if (!url || !pause || !speed || !status)
            return preferenceFailure("download widgets");
        url->setPlainText("https://example.com/keep-input");
        if (speed->text() != u"512.00 B/s")
            return preferenceFailure("English speed format");

        const auto chinese = language->findData(QString{"zh-CN"});
        language->setCurrentIndex(chinese);
        if (!until([&] { return pause->text() == u"暂停" && dialog.windowTitle() == u"新建下载任务"; }) ||
            settings->text() != u"设置" || tabs->tabText(1) != u"已完成" || tabs->currentIndex() != 1 ||
            !settings->isChecked() || window.windowTitle() != title || language->currentIndex() != chinese ||
            language->itemText(0) != u"跟随系统" || status->text() != u"下载中" ||
            speed->text() != u"512.00 B/s" || dialog.downloadUrl() != u"https://example.com/keep-input")
            return preferenceFailure("Chinese UI or preserved state");
        card.setTask(task, 1536);
        if (speed->text() != u"1.50 KiB/s")
            return preferenceFailure("Chinese UI KiB/s format");
        card.setTask(task, 2 * 1024 * 1024);
        if (speed->text() != u"2.00 MiB/s")
            return preferenceFailure("Chinese UI MiB/s format");
        language->setCurrentIndex(language->findData(QString{"en"}));
        if (!until([&] { return pause->text() == u"Pause" && settings->text() == u"Settings"; }) ||
            speed->text() != u"2.00 MiB/s" || language->itemText(0) != u"System Language")
            return preferenceFailure("English UI");

        theme->setCurrentIndex(theme->findData(static_cast<int>(GuiTheme::Dark)));
        if (savedGuiTheme() != GuiTheme::Dark || QApplication::palette().color(QPalette::Window) == lightColor ||
            settings->icon().isNull() || settings->icon().cacheKey() == lightIcon)
            return preferenceFailure("dark theme");
        theme->setCurrentIndex(theme->findData(static_cast<int>(GuiTheme::System)));
        QApplication::processEvents();
        const auto systemColor = QApplication::palette().color(QPalette::Window);
        // Simulate Qt replacing the palette when the platform reports an appearance change.
        auto* hints = QGuiApplication::styleHints();
        auto palette = QApplication::palette();
        palette.setColor(QPalette::Window, Qt::magenta);
        emit hints->colorSchemeChanged(hints->colorScheme());
        QApplication::setPalette(palette);
        if (!until([&] { return QApplication::palette().color(QPalette::Window) == systemColor; }) ||
            savedGuiTheme() != GuiTheme::System)
            return preferenceFailure("system theme after palette change");
        theme->setCurrentIndex(theme->findData(static_cast<int>(GuiTheme::Light)));
        if (savedGuiTheme() != GuiTheme::Light || QApplication::palette().color(QPalette::Window) != lightColor)
            return preferenceFailure("light theme");
        language->setCurrentIndex(language->findData(QString{"system"}));
        if (savedGuiLanguage() != u"system")
            return preferenceFailure("system language preference");
        theme->setCurrentIndex(theme->findData(static_cast<int>(GuiTheme::Dark)));
        language->setCurrentIndex(chinese);
        if (!until([&] { return settings->text() == u"设置"; }) || theme->currentText() != u"深色主题")
            return preferenceFailure("theme labels after translation");
    }

    QFile settingsFile(appData.filePath("settings.json"));
    if (!settingsFile.open(QIODevice::ReadOnly))
        return preferenceFailure("settings file");
    const auto saved = AppConfig::json::parse(settingsFile.readAll().toStdString(), nullptr, false);
    settingsFile.close();
    if (saved.is_discarded() || saved["basic"]["language"] != "zh-CN" ||
        saved["basic"]["style"] != static_cast<int>(GuiTheme::Dark))
        return preferenceFailure("saved language and theme codes");
    applyGuiLanguage("en");
    applyGuiTheme(GuiTheme::Light);
    applyGuiLanguage(savedGuiLanguage());
    applySavedGuiTheme();
    {
        MainWindow restored(history);
        if (restored.findChild<QToolButton*>("settingsToolButton")->text() != u"设置" ||
            restored.findChild<QComboBox*>("languageComboBox")->currentData().toString() != u"zh-CN" ||
            restored.findChild<QComboBox*>("styleComboBox")->currentData().toInt() != static_cast<int>(GuiTheme::Dark) ||
            QApplication::palette().color(QPalette::Window) != QColor("#151c29"))
            return preferenceFailure("startup preferences");
    }
    config.setBasic("language", "en");
    config.setBasic("style", static_cast<int>(GuiTheme::Light));
    applySavedGuiTheme();
    return applyGuiLanguage(savedGuiLanguage());
}

} // namespace

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    Q_INIT_RESOURCE(resources);

    QTemporaryDir folder(QDir::temp().filePath("flowd-下载-XXXXXX"));
    QTemporaryDir appData(QDir::temp().filePath("flowd-settings-XXXXXX"));
    QTcpServer server;
    if (!folder.isValid() || !appData.isValid() || !server.listen(QHostAddress::LocalHost))
        return fail("Cannot set up GUI test");
    qputenv("FLOWD_DATA_DIR", appData.path().toLocal8Bit());
    if (!checksPreferences(folder, appData))
        return fail("Language or theme did not switch live or restore saved preferences");
    if (!checksWorkspaceLayout(folder))
        return fail("Workspace did not present correct empty states, navigation, or scrollable settings");
    if (!checksClipboardBeforePrefilling())
        return fail("New download dialog must only prefill a supported, valid clipboard URL");
    if (!checksAdvancedDownloadLayout())
        return fail("Advanced download inputs must stay readable and scrollable when expanded");
    constexpr auto block = flowd::MiB; // Auto minimum for this small fixture with one worker.
    const QByteArray data = QByteArray(block, 'x') + QByteArray(13, 'y');
    const QString customName = "重命名的文件.bin";
    const auto output = folder.filePath(customName);
    const auto history = folder.filePath("history.db");
    const auto completedFile = folder.filePath("completed.bin");
    const auto longPendingFile = folder.filePath(QString(180, QChar('a')) + ".bin");
    const auto longSource = "https://example.com/download?signature=" + QString(1400, QChar('x'));
    if (!seedHistory(history, completedFile, longPendingFile, longSource))
        return fail("Cannot seed download history");
    if (QFile f(completedFile); !f.open(QIODevice::WriteOnly) || f.write("output") != 6)
        return fail("Cannot create completed output");
    bool hold = true;
    int firstBlockRequests = 0;
    int finalBlockRequests = 0;
    bool expectTaskHeaders = true;
    bool requestsMatchHeaders = true;
    QTcpServer redirected;
    if (!redirected.listen(QHostAddress::LocalHost))
        return fail("Cannot set up the redirected HTTP origin");
    const auto acceptConnection = [&](QTcpServer& listener) {
        auto* socket = listener.nextPendingConnection();
        const bool isOriginalOrigin = &listener == &server;
        QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        QObject::connect(socket, &QTcpSocket::readyRead, &listener, [&, socket, isOriginalOrigin] {
            if (!socket->peek(socket->bytesAvailable()).contains("\r\n\r\n"))
                return;
            const auto headers = socket->readAll().toLower();
            const bool expectsPrivate = expectTaskHeaders && isOriginalOrigin;
            const bool hasPrivate = headers.contains("\r\nreferer: https://example.test/downloads\r\n") &&
                headers.contains("\r\ncookie: session=test-value\r\n");
            const bool hasNoPrivate = !headers.contains("\r\nreferer:") && !headers.contains("\r\ncookie:");
            const QByteArray expectedAgent = expectTaskHeaders ? "flowd-task-test/1" : "flowd-gui-test/1";
            requestsMatchHeaders &= headers.contains("\r\nuser-agent: " + expectedAgent + "\r\n") &&
                (expectsPrivate ? hasPrivate : hasNoPrivate);
            qint64 offset = 0;
            qint64 length = 1;
            if (headers.contains("\r\nrange: bytes=0-" + QByteArray::number(block - 1) + "\r\n")) {
                ++firstBlockRequests;
                length = block;
            } else if (headers.contains("\r\nrange: bytes=" + QByteArray::number(block) + '-' +
                                        QByteArray::number(block + 12) + "\r\n")) {
                if (expectsPrivate) {
                    socket->write("HTTP/1.1 302 Found\r\nConnection: close\r\nContent-Length: 0\r\n"
                                  "Location: http://127.0.0.1:" + QByteArray::number(redirected.serverPort()) +
                                  "/gui-test.bin\r\n\r\n");
                    socket->disconnectFromHost();
                    return;
                }
                ++finalBlockRequests;
                if (hold)
                    return;
                offset = block;
                length = 13;
            }
            const auto response = "HTTP/1.1 206 Partial Content\r\nConnection: close\r\nETag: \"gui\"\r\n"
                "Content-Range: bytes " + QByteArray::number(offset) + '-' + QByteArray::number(offset + length - 1) +
                '/' + QByteArray::number(data.size()) + "\r\nContent-Length: " + QByteArray::number(length) +
                "\r\n\r\n";
            socket->write(response);
            socket->write(data.constData() + offset, length);
            socket->disconnectFromHost();
        });
    };
    QObject::connect(&server, &QTcpServer::newConnection, &server, [&] { acceptConnection(server); });
    QObject::connect(&redirected, &QTcpServer::newConnection, &redirected, [&] { acceptConnection(redirected); });

    const auto source = QString{"http://127.0.0.1:%1/gui-test.bin"}.arg(server.serverPort());
    {
        if (!applyGuiTheme(GuiTheme::Light) || app.styleSheet().isEmpty())
            return fail("Could not load the original light stylesheet");
        MainWindow window(history);
        window.show();
        const auto iconsWork = [&] {
            for (const auto* name : {"menuToolButton", "newDownloadToolButton", "downloadListToolButton",
                                     "settingsToolButton", "helpToolButton"}) {
                const auto* button = window.findChild<QToolButton*>(name);
                // QIcon can be non-null even when no SVG decoder can render it.
                if (!button || button->icon().pixmap(button->iconSize()).isNull()) {
                    std::fprintf(stderr, "Cannot render sidebar icon: %s\n", name);
                    return false;
                }
            }
            return true;
        };
        if (!iconsWork())
            return fail("Light theme could not render the original sidebar icons");
        const auto light = app.styleSheet();
        if (!applyGuiTheme(GuiTheme::Dark) || app.styleSheet() == light || !iconsWork())
            return fail("Dark theme or its sidebar icons are unavailable");
        auto* active = window.findChild<QListWidget*>("downloadingListWidget");
        auto* completed = window.findChild<QListWidget*>("completedListWidget");
        if (active->count() != 1 || completed->count() != 1)
            return fail("Saved history was not loaded into the download lists");
        // Cover the original list, sidebar and settings controls in both themes at the minimum width.
        auto* tabs = window.findChild<QTabWidget*>("tabWidget");
        auto* menu = window.findChild<QToolButton*>("menuToolButton");
        window.resize(window.minimumWidth(), 460);
        for (const auto theme : {GuiTheme::Light, GuiTheme::Dark}) {
            if (!applyGuiTheme(theme))
                return fail("Cannot switch list theme");
            tabs->setCurrentIndex(0);
            QCoreApplication::processEvents();
            auto* card = active->itemWidget(active->item(0));
            auto* fileName = card->findChild<QLabel*>("fileNameLabel");
            if (active->horizontalScrollBar()->maximum() != 0 || fileName->text().isEmpty() ||
                fileName->text() == fileName->accessibleName() || !fileName->text().endsWith(".bin"))
                return fail("Long filename was not elided to the download list width");
            for (auto* name : {"pauseButton", "openFileButton", "deleteButton", "moreInfoButton"}) {
                const auto* button = action(active, 0, name);
                if (!button || !button->isVisible() || !active->viewport()->rect().contains(
                        QRect(button->mapTo(active->viewport(), QPoint{}), button->size())))
                    return fail("Long filename clipped a download action");
            }
            if (!checkTaskDetails(active, 0, longPendingFile, longSource, "Paused", false))
                return fail("More did not present usable details for a paused task with a long path and URL");
            if (!checkProgressDisplay())
                return fail("Download progress did not render the expected track, status, or percentage");
            tabs->setCurrentIndex(1);
            QCoreApplication::processEvents();
            if (!checkTaskDetails(completed, 0, completedFile, "https://example.com/completed.bin", "Completed", true))
                return fail("More did not present usable details for a completed task");
            const auto* finishedProgress = completed->itemWidget(completed->item(0))->findChild<QLabel*>("progressLabel");
            if (!finishedProgress || !finishedProgress->isVisible() || finishedProgress->text() != "100%")
                return fail("Completed download did not display 100% next to the progress track");
            tabs->setCurrentIndex(0);
            const int expandedWidth = active->viewport()->width();
            menu->click();
            QCoreApplication::processEvents();
            if (active->viewport()->width() <= expandedWidth || active->horizontalScrollBar()->maximum() != 0)
                return fail("Collapsing the sidebar did not free space for the download list");
            menu->click();

            window.findChild<QToolButton*>("settingsToolButton")->click();
            auto* combo = window.findChild<QComboBox*>("styleComboBox");
            combo->showPopup();
            QCoreApplication::processEvents();
            const auto palette = combo->view()->palette();
            combo->hidePopup();
            if (std::abs(qGray(palette.text().color().rgb()) - qGray(palette.base().color().rgb())) < 125 ||
                std::abs(qGray(palette.highlightedText().color().rgb()) - qGray(palette.highlight().color().rgb())) < 125)
                return fail("Theme picker popup has insufficient contrast");
            window.findChild<QToolButton*>("downloadListToolButton")->click();
        }
        tabs->setCurrentIndex(1);
        if (!confirmRemoval(completed, 0, true, true, QMessageBox::Cancel) ||
            completed->count() != 1 || !QFile::exists(completedFile))
            return fail("Cancelling removal changed history or deleted the output");
        if (!confirmRemoval(completed, 0, true, false, QMessageBox::Ok) ||
            completed->count() != 0 || !QFile::exists(completedFile))
            return fail("Removing only the history affected the file");
        auto* configuredPath = window.findChild<QLineEdit*>("savePathLineEdit");
        configuredPath->setText(folder.path());
        QMetaObject::invokeMethod(configuredPath, "editingFinished");
        auto* userAgent = window.findChild<QLineEdit*>("userAgentLineEdit");
        userAgent->insert("FlowD-GUI-Test/1");
        if (!addThroughDialog(window, source, {}, true, customName))
            return fail("Could not add a GUI task using the configured default directory");
        if (!until([&] { return finalBlockRequests == 1; }) || active->count() != 2)
            return fail("The original GUI did not start a real background transfer");
        if (!checkTaskDetails(active, 1, output, source, "Downloading", false))
            return fail("More did not present usable details for a running task");
        auto* pause = action(active, 1, "pauseButton");
        pause->click();
        if (!until([&] { return pause->isEnabled() && pause->text() == "Continue"; }) || QFile::exists(output))
            return fail("GUI did not pause and save resumable state");
        if (!confirmRemoval(active, 1, false, false, QMessageBox::Cancel) || active->count() != 2)
            return fail("An incomplete task offered to delete a finished output or did not cancel removal");
    }
    {
        expectTaskHeaders = false;
        MainWindow window(history);
        auto* active = window.findChild<QListWidget*>("downloadingListWidget");
        auto* completed = window.findChild<QListWidget*>("completedListWidget");
        if (active->count() != 2 || completed->count() != 0)
            return fail("Paused task did not survive restart or deleted completed task reappeared");
        if (action(active, 1, "pauseButton")->text() != "Continue" ||
            window.findChild<QLineEdit*>("userAgentLineEdit")->text() != "FlowD-GUI-Test/1")
            return fail("Manual pause or custom User-Agent did not survive reopening the window");
        hold = false;
        action(active, 1, "pauseButton")->click();
        if (!until([&] { return completed->count() == 1; }) || active->count() != 1 ||
            firstBlockRequests != 1 || finalBlockRequests != 2 || !QFile::exists(output) ||
            QFile::exists(folder.filePath("gui-test.bin")))
            return fail("GUI after restart did not request only the missing range");
        const auto second = folder.filePath("下载 папка");
        if (!QDir().mkpath(second))
            return fail("Cannot create second destination");
        hold = true;
        if (!addThroughDialog(window, source, second) || !until([&] { return finalBlockRequests == 3; }))
            return fail("Could not start the second GUI task");
    }
    {
        MainWindow window(history);
        auto* active = window.findChild<QListWidget*>("downloadingListWidget");
        auto* resume = active->count() == 2 ? action(active, 1, "pauseButton") : nullptr;
        if (!resume || resume->text() != "Continue")
            return fail("A download interrupted by shutdown must reopen paused");
        hold = false;
        resume->click();
        window.show();
        window.findChild<QTabWidget*>("tabWidget")->setCurrentIndex(1);
        auto* completed = window.findChild<QListWidget*>("completedListWidget");
        if (!until([&] { return completed->count() == 2; }) ||
            !QFile::exists(folder.filePath("下载 папка/gui-test.bin")) ||
            firstBlockRequests != 2 || finalBlockRequests != 4 || !requestsMatchHeaders)
            return fail("Interrupted task did not resume from checkpoint or HTTP headers differed from expectations");

        const auto secondOutput = folder.filePath("下载 папка/gui-test.bin");
        const auto backup = secondOutput + ".backup";
        if (!QFile::rename(secondOutput, backup) || !QDir().mkpath(secondOutput))
            return fail("Could not replace a test output with a directory");
        if (!confirmRemoval(completed, 1, true, true, QMessageBox::Ok))
            return fail("Could not confirm deletion of a replaced output");
        auto* warning = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
        if (!warning || warning->icon() != QMessageBox::Warning ||
            completed->count() != 2 || !QFileInfo(secondOutput).isDir())
            return fail("Unsafe output removal did not preserve the directory and history");
        warning->button(QMessageBox::Ok)->click();
        if (!QDir().rmdir(secondOutput) || !QFile::rename(backup, secondOutput))
            return fail("Could not restore the test output file");

        if (!confirmRemoval(completed, 1, true, true, QMessageBox::Ok) ||
            completed->count() != 1 || QFile::exists(secondOutput) || !QFile::exists(output) || !QFile::exists(completedFile))
            return fail("Deleting a completed download did not remove only its own output and history");
    }
    {
        MainWindow window(history);
        if (window.findChild<QListWidget*>("completedListWidget")->count() != 1)
            return fail("The deleted completed task reappeared after restart");
    }
    QFile file(output);
    if (!file.open(QIODevice::ReadOnly) || file.readAll() != data)
        return fail("GUI published incorrect bytes");
    const bool timeoutLogged = checksTimedOutDownload(folder, appData);
    spdlog::shutdown(); // Close the log file before the temporary directory is removed on Windows.
    if (!timeoutLogged)
        return fail("GUI did not report or log an incomplete download timeout correctly");
    return 0;
}
