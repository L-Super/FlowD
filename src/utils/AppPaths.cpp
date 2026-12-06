//
// Created by LMR on 24-9-3.
//

#include "AppPaths.h"
#include <QCoreApplication>
#include <QDir>
#include <QStandardPaths>

namespace utils {
AppPaths::AppPaths()
{
    QCoreApplication::setApplicationName("FlowD");
    const auto configured = qEnvironmentVariable("FLOWD_DATA_DIR");
    dataDirectory_ = configured.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)
                                       : QDir(configured).absolutePath();
    createDir(dataDirectory_);
    logDirectory_ = QDir(dataDirectory_).filePath("logs");
    createDir(logDirectory_);
}

const QString& AppPaths::dataDirectory()
{
    return dataDirectory_;
}

const QString& AppPaths::logDirectory()
{
    return logDirectory_;
}

QString AppPaths::settingsFilePath()
{
    return dataDirectory_ + "/settings.json";
}

QString AppPaths::downloadHistoryPath()
{
    return dataDirectory_ + "/flowd_data.db";
}

void AppPaths::createDir(const QString& path)
{
    QDir dir(path);
    if (!dir.exists()) {
        QDir().mkpath(path);
    }
}
} // namespace utils
