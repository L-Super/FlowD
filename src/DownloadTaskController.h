#pragma once

#include "DownloadHistoryStore.h"

#include <QObject>

#include <future>
#include <map>
#include <thread>

class DownloadTaskController : public QObject {
    Q_OBJECT
public:
    explicit DownloadTaskController(const QString& historyPath);
    ~DownloadTaskController() override;
    void restore();
    QString add(const QString& source, const QString& directory, int workers,
                const flowd::HttpRequestHeaders& headers = {}, const QString& fileName = {});
    void toggle(const QString& id);
    void remove(const QString& id, bool deleteFiles);

signals:
    void changed(const DownloadTaskRecord& task);
    void progress(const DownloadTaskRecord& task, double speed);
    void completed(const DownloadTaskRecord& task);
    void removed(const QString& id);
    void persistenceError(const QString& error);
    void fileRemovalError(const QString& error);

private:
    struct Entry {
        DownloadTaskRecord task;
        flowd::HttpRequestHeaders headers;
        std::future<std::pair<flowd::DownloadResult, flowd::DownloadProgress>> outcome;
        std::jthread worker;
    };
    void start(Entry& entry);
    void finish(const QString& id, const flowd::DownloadResult& result, const flowd::DownloadProgress& last);
    void apply(Entry& entry, const flowd::DownloadResult& result, const flowd::DownloadProgress& last);
    void save(const DownloadTaskRecord& task);

    DownloadHistoryStore history_;
    std::map<QString, Entry> tasks_;
};
