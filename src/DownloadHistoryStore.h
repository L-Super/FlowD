#pragma once

#include "DownloadTaskRecord.h"

#include <QSqlDatabase>
#include <QString>

#include <vector>

// Owned and used exclusively on the GUI thread. This is a history catalog, not a resume authority.
class DownloadHistoryStore {
public:
    explicit DownloadHistoryStore(const QString& path);
    ~DownloadHistoryStore();
    DownloadHistoryStore(const DownloadHistoryStore&) = delete;
    DownloadHistoryStore& operator=(const DownloadHistoryStore&) = delete;

    std::vector<DownloadTaskRecord> load();
    bool store(const DownloadTaskRecord& task);
    bool remove(const QString& id);
    QString error() const { return error_; }

private:
    void initialize();
    QString name_;
    QSqlDatabase db_;
    QString error_;
    bool ready_ = false;
};
