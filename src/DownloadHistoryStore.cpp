#include "DownloadHistoryStore.h"

#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>
#include <QVariant>
#include <nlohmann/json.hpp>

#include <algorithm>

namespace {

QString stateName(DownloadTaskState state)
{
    switch (state) {
    case DownloadTaskState::Running: return "running";
    case DownloadTaskState::Pausing: return "pausing";
    case DownloadTaskState::Paused: return "paused";
    case DownloadTaskState::Failed: return "failed";
    case DownloadTaskState::Completed: return "completed";
    }
    return "paused";
}

QVariant text(const QString& value) { return value.isNull() ? QVariant(QString("")) : QVariant(value); }

} // namespace

DownloadHistoryStore::DownloadHistoryStore(const QString& path) : name_(QUuid::createUuid().toString(QUuid::WithoutBraces))
{
    db_ = QSqlDatabase::addDatabase("QSQLITE", name_);
    db_.setDatabaseName(path);
    db_.setConnectOptions("QSQLITE_BUSY_TIMEOUT=1500");
    if (!db_.open()) {
        error_ = db_.lastError().text();
        return;
    }
    initialize();
}

DownloadHistoryStore::~DownloadHistoryStore()
{
    db_.close();
    db_ = {};
    QSqlDatabase::removeDatabase(name_);
}

void DownloadHistoryStore::initialize()
{
    QSqlQuery query(db_);
    ready_ = query.exec(R"(
        CREATE TABLE IF NOT EXISTS flowd_tasks (
            id TEXT PRIMARY KEY NOT NULL, protocol TEXT NOT NULL, source TEXT NOT NULL,
            destination TEXT NOT NULL, destination_kind INTEGER NOT NULL, workers INTEGER NOT NULL,
            state TEXT NOT NULL, total INTEGER NOT NULL, durable_bytes INTEGER NOT NULL,
            error TEXT NOT NULL, files_json TEXT NOT NULL,
            created_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP,
            updated_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP, completed_at TEXT
        )
    )");
    if (!ready_)
        error_ = query.lastError().text();
}

std::vector<DownloadTaskRecord> DownloadHistoryStore::load()
{
    std::vector<DownloadTaskRecord> tasks;
    if (!ready_)
        return tasks;
    QSqlQuery q(db_);
    if (!q.exec(R"(
        SELECT id, protocol, source, destination, destination_kind, workers,
               state, total, durable_bytes, error, files_json
        FROM flowd_tasks ORDER BY created_at, rowid
    )")) {
        error_ = q.lastError().text();
        return tasks;
    }
    while (q.next()) {
        DownloadTaskRecord task;
        task.id = q.value(0).toString();
        task.protocol = q.value(1).toString();
        task.source = q.value(2).toString();
        task.destination = q.value(3).toString();
        task.destinationKind = q.value(4).toInt() == static_cast<int>(flowd::DestinationKind::Directory)
            ? flowd::DestinationKind::Directory : flowd::DestinationKind::File;
        task.workers = std::max(1, q.value(5).toInt());
        const auto state = q.value(6).toString();
        task.state = state == "completed" ? DownloadTaskState::Completed : state == "failed" ? DownloadTaskState::Failed : DownloadTaskState::Paused;
        task.total = q.value(7).toLongLong();
        task.checkpointed = q.value(8).toLongLong();
        task.received = task.state == DownloadTaskState::Completed ? std::max<qint64>(0, task.total) : task.checkpointed;
        task.error = q.value(9).toString();
        const auto files = nlohmann::json::parse(q.value(10).toString().toStdString(), nullptr, false);
        if (files.is_array()) {
            for (const auto& path : files)
                if (path.is_string())
                    task.files.append(QString::fromStdString(path.get_ref<const std::string&>()));
        }
        tasks.push_back(std::move(task));
    }
    if (q.lastError().isValid())
        error_ = q.lastError().text();
    return tasks;
}

bool DownloadHistoryStore::store(const DownloadTaskRecord& task)
{
    if (!ready_)
        return false;
    auto files = nlohmann::json::array();
    for (const auto& path : task.files)
        files.push_back(path.toStdString());
    QSqlQuery q(db_);
    q.prepare(R"(
        INSERT INTO flowd_tasks (id, protocol, source, destination, destination_kind, workers,
            state, total, durable_bytes, error, files_json, completed_at)
        VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, CASE WHEN ? = 'completed' THEN CURRENT_TIMESTAMP END)
        ON CONFLICT(id) DO UPDATE SET state = excluded.state, total = excluded.total,
            durable_bytes = excluded.durable_bytes, error = excluded.error, files_json = excluded.files_json,
            updated_at = CURRENT_TIMESTAMP, completed_at = coalesce(flowd_tasks.completed_at, excluded.completed_at)
    )");
    q.addBindValue(task.id);
    q.addBindValue(task.protocol);
    q.addBindValue(task.source);
    q.addBindValue(task.destination);
    q.addBindValue(static_cast<int>(task.destinationKind));
    q.addBindValue(task.workers);
    q.addBindValue(stateName(task.state));
    q.addBindValue(task.total);
    q.addBindValue(task.checkpointed);
    q.addBindValue(text(task.error));
    q.addBindValue(QString::fromStdString(files.dump()));
    q.addBindValue(stateName(task.state));
    if (q.exec()) {
        error_.clear();
        return true;
    }
    error_ = q.lastError().text();
    return false;
}

bool DownloadHistoryStore::remove(const QString& id)
{
    if (!ready_)
        return false;
    QSqlQuery q(db_);
    q.prepare("DELETE FROM flowd_tasks WHERE id = ?");
    q.addBindValue(id);
    if (q.exec()) {
        error_.clear();
        return true;
    }
    error_ = q.lastError().text();
    return false;
}
