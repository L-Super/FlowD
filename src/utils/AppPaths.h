//
// Created by LMR on 24-9-3.
//

#pragma once
#include <QString>

namespace utils {
class AppPaths {
public:
    const QString& dataDirectory();
    const QString& logDirectory();
    QString settingsFilePath();
    QString downloadHistoryPath();

public:
    static AppPaths& instance()
    {
        static AppPaths p;
        return p;
    }
    AppPaths(const AppPaths&) = delete;
    AppPaths& operator=(const AppPaths&) = delete;
    AppPaths(AppPaths&&) = delete;
    AppPaths& operator=(AppPaths&&) = delete;

private:
    AppPaths();
    ~AppPaths() = default;
    void createDir(const QString& dir);

private:
    QString dataDirectory_;
    QString logDirectory_;
};
} // namespace utils
