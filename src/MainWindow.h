#pragma once

#include <memory>
#include <QWidget>

QT_BEGIN_NAMESPACE
namespace Ui {
    class MainWindow;
}
QT_END_NAMESPACE

class DownloadTaskController;

class QButtonGroup;
class QSystemTrayIcon;
class DownloadListWidget;
class HelpWidget;
class SettingsWidget;

class MainWindow : public QWidget {
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);
    explicit MainWindow(const QString& historyPath, QWidget* parent = nullptr);
    ~MainWindow() override;

protected:
    void changeEvent(QEvent* event) override;

protected slots:
    void onToolMenuClicked();
    void toolButtonClicked(int index);
    void newDownloadTask();

private:
    void minimizeSidebar(bool minimize);
    void refreshNavigationText();

private:
    Ui::MainWindow* ui;
    DownloadListWidget* downloadListWidget;
    SettingsWidget* settingsWidget;
    HelpWidget* helpWidget;
    QButtonGroup* buttonGroup;
    QSystemTrayIcon* trayIcon = nullptr;
    bool sidebarMinimized = false;
    std::unique_ptr<DownloadTaskController> controller;
};
