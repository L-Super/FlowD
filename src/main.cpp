#include <QApplication>
#include <QIcon>
#include <QResource>
#include <SingleApplication>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "AppConfig.h"
#include "GuiLanguage.h"
#include "GuiTheme.h"
#include "LoginStartup.h"
#include "Logger.hpp"
#include "MainWindow.h"
#include "AppPaths.h"
#include "utils/WindowsVersion.h"
#include "version.h"

void initLogger()
{
    std::string filepath = QString(utils::AppPaths::instance().logDirectory() + "/flowd.log").toStdString();
    Log::instance("FlowD", filepath);
    Log::setLevel(1);
}

int main(int argc, char* argv[])
{
#if _WIN32
    // TODO: 目前为Qt环境，启用可能会导致其他问题
    // 设置标准库调用系统 API 所用的编码，用于 fopen，ifstream 等函数
    // setlocale(LC_ALL, ".UTF-8");
    // 设置控制台输出编码
    SetConsoleOutputCP(CP_UTF8);
    // 设置控制台输入编码，用于 std::cin
    SetConsoleCP(CP_UTF8);
#endif

    SingleApplication a(argc, argv);
    a.setApplicationName("FlowD");

    // Link and register the Qt resources embedded in flowd_widgets.
    Q_INIT_RESOURCE(resources);

    initLogger();
    applyGuiLanguage(savedGuiLanguage());
    applySavedGuiTheme();

#if defined(Q_OS_WIN)
    a.setWindowIcon(QIcon(":/resources/win/logo.ico"));
#elif defined(Q_OS_MAC)
    a.setWindowIcon(QIcon(":/resources/mac/logo.icns"));
#else
    a.setWindowIcon(QIcon(":/resources/logo.png"));
#endif

    spdlog::info("App launched. Version:{}", VERSION_STR);
    spdlog::info("Data directory:{}", utils::AppPaths::instance().dataDirectory());
#ifdef Q_OS_WIN
    spdlog::info("Current Windows system is Windows 11 or greater: {}", utils::isWin11OrGreater());
#endif

    if (AppConfig::instance().getBasic<bool>("auto_startup").value_or(false)) {
        const auto error = setOpenAtLogin(true);
        if (!error.isEmpty())
            spdlog::warn("Could not register open at login: {}", error.toStdString());
    }

    MainWindow w;
    w.show();

    QObject::connect(&a, &SingleApplication::instanceStarted, &w, &MainWindow::show);

    return QApplication::exec();
}
