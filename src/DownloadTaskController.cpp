#include "DownloadTaskController.h"
#include "AppConfig.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QUuid>

#include <algorithm>
#include <future>
#include <spdlog/spdlog.h>

namespace {

bool sameDestination(const QString& a, const QString& b)
{
#ifdef Q_OS_WIN
    constexpr auto caseMode = Qt::CaseInsensitive;
#else
    constexpr auto caseMode = Qt::CaseSensitive;
#endif
    return QDir::cleanPath(QFileInfo(a).absoluteFilePath()).compare(
               QDir::cleanPath(QFileInfo(b).absoluteFilePath()), caseMode) == 0;
}

const char* errorName(flowd::DownloadErrorCode code)
{
    using enum flowd::DownloadErrorCode;
    switch (code) {
    case InvalidRequest: return "invalid_request";
    case UnsupportedProtocol: return "unsupported_protocol";
    case Cancelled: return "cancelled";
    case DestinationBusy: return "destination_busy";
    case DestinationExists: return "destination_exists";
    case Network: return "network";
    case Timeout: return "timeout";
    case InvalidResponse: return "invalid_response";
    case RemoteChanged: return "remote_changed";
    case InvalidCheckpoint: return "invalid_checkpoint";
    case CheckpointIo: return "checkpoint_io";
    case DiskFull: return "disk_full";
    case StorageIo: return "storage_io";
    case Internal: return "internal";
    }
    return "unknown";
}

} // namespace

// Result handoff is also retained outside the event queue so normal application shutdown can
// save an outcome even if the final queued invocation has not been delivered yet.
DownloadTaskController::DownloadTaskController(const QString& historyPath) : history_(historyPath) {}

DownloadTaskController::~DownloadTaskController()
{
    for (auto& [id, entry] : tasks_)
        entry.worker.request_stop();
    for (auto& [id, entry] : tasks_) {
        if (!entry.worker.joinable())
            continue;
        entry.worker.join();
        const auto& [result, last] = entry.outcome.get();
        apply(entry, result, last);
        if (!history_.store(entry.task))
            spdlog::error("Could not persist download history on shutdown");
    }
}

void DownloadTaskController::restore()
{
    for (auto& task : history_.load()) {
        const auto id = task.id;
        auto [it, inserted] = tasks_.try_emplace(id);
        if (inserted) {
            it->second.task = std::move(task);
            emit changed(it->second.task);
        }
    }
    if (!history_.error().isEmpty())
        emit persistenceError(history_.error());
}

QString DownloadTaskController::add(const QString& source, const QString& directory, int workers,
                                    const flowd::HttpRequestHeaders& headers, const QString& fileName)
{
    flowd::DownloadDestination output{directory, flowd::DestinationKind::Directory};
    if (!fileName.isEmpty()) {
        static const QRegularExpression invalid(R"([<>:"/\\|?*\x00-\x1f\x7f])");
        static const QRegularExpression device(R"(^(CON|PRN|AUX|NUL|COM[0-9¹²³]|LPT[0-9¹²³])(?:\.|$))",
                                               QRegularExpression::CaseInsensitiveOption);
        if (invalid.match(fileName).hasMatch() || device.match(fileName).hasMatch() ||
            fileName.endsWith(u'.') || fileName.endsWith(u' '))
            return tr("Enter a valid file name without a path.");
        output = {QDir(directory).filePath(fileName), flowd::DestinationKind::File};
    }
    const flowd::DownloadOptions options{source.toStdString(), output, workers, false, {}};
    for (const auto* header : {&headers.userAgent, &headers.referer, &headers.cookie}) {
        if (std::ranges::any_of(*header, [](unsigned char c) { return (c < 32 && c != '\t') || c == 127; }))
            return tr("Enter each HTTP header value on a single line without control characters.");
    }
    const auto target = flowd::prepareDownload(options);
    if (!target)
        return target.error().message;
    const auto& destination = target->destination.path;
    const QFileInfo file(destination);
    if (target->destination.kind == flowd::DestinationKind::File && (file.exists() || file.isSymLink()))
        return tr("The destination already exists. It will not be overwritten.");
    for (const auto& [id, entry] : tasks_) {
        if (entry.task.state != DownloadTaskState::Completed &&
            sameDestination(entry.task.destination, destination))
            return tr("A task already uses this destination. Resume it or remove it from the list first.");
    }
    DownloadTaskRecord task;
    task.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    task.protocol = QString::fromStdString(target->protocol);
    task.source = source;
    task.destination = destination;
    task.destinationKind = target->destination.kind;
    task.workers = workers;
    if (!history_.store(task))
        return tr("Could not save download history: %1").arg(history_.error());
    const auto id = task.id;
    auto& entry = tasks_[id];
    entry.task = std::move(task);
    entry.headers = headers;
    start(entry);
    return {};
}

void DownloadTaskController::toggle(const QString& id)
{
    const auto it = tasks_.find(id);
    if (it == tasks_.end())
        return;
    auto& entry = it->second;
    switch (entry.task.state) {
    case DownloadTaskState::Running:
        entry.task.state = DownloadTaskState::Pausing;
        entry.worker.request_stop();
        emit changed(entry.task);
        break;
    case DownloadTaskState::Paused:
    case DownloadTaskState::Failed:
        start(entry);
        break;
    default:
        break;
    }
}

void DownloadTaskController::remove(const QString& id, bool deleteFiles)
{
    const auto it = tasks_.find(id);
    if (it == tasks_.end() || it->second.worker.joinable())
        return;
    const auto& task = it->second.task;
    if (deleteFiles) {
        if (task.state != DownloadTaskState::Completed || task.files.isEmpty())
            return;
        // Only touch recorded outputs, never the destination directory or unfinished sidecars.
        QStringList files;
        for (const auto& path : task.files) {
            const QFileInfo info(path);
            if (!info.isAbsolute() || !info.isNativePath() || info.isSymbolicLink() ||
                (info.exists() && !info.isFile())) {
                emit fileRemovalError(tr("Not a regular local file: %1").arg(QDir::toNativeSeparators(path)));
                return;
            }
            if (!info.exists() || files.contains(path))
                continue;
            const auto claimedByOtherTask = std::ranges::any_of(tasks_, [&](const auto& other) {
                if (other.first == id)
                    return false;
                const auto& row = other.second.task;
                return sameDestination(path, row.destination) || std::ranges::any_of(row.files, [&](const auto& file) {
                    return sameDestination(path, file);
                });
            });
            if (claimedByOtherTask) {
                emit fileRemovalError(tr("Another download also references this file: %1")
                                          .arg(QDir::toNativeSeparators(path)));
                return;
            }
            files.append(path);
        }
        for (const auto& path : files) {
            QFile file(path);
            if (!file.remove()) {
                emit fileRemovalError(tr("Could not delete %1: %2").arg(QDir::toNativeSeparators(path), file.errorString()));
                return;
            }
        }
    }
    if (!history_.remove(id)) {
        emit persistenceError(history_.error());
        return;
    }
    tasks_.erase(it);
    emit removed(id);
}

void DownloadTaskController::start(Entry& entry)
{
    auto& task = entry.task;
    const auto logId = QRandomGenerator::global()->generate64() | 1;
    flowd::DownloadOptions options{task.source.toStdString(), {task.destination, task.destinationKind},
                                       task.workers, false, {}, logId};
    options.http.headers = entry.headers;
    if (options.http.headers.userAgent.isEmpty()) {
        auto agent = QString::fromStdString(AppConfig::instance().getAdvance<std::string>("user_agent").value_or(""));
        for (auto& character : agent) {
            if (character.unicode() < 32 || character.unicode() == 127)
                character = u' ';
        }
        options.http.headers.userAgent = agent.trimmed().toUtf8();
    }
    const auto id = task.id;
    task.error.clear();
    spdlog::info("download [{}] GUI attempt started; requested_workers={}", logId, task.workers);
    try {
        std::promise<std::pair<flowd::DownloadResult, flowd::DownloadProgress>> outcome;
        entry.outcome = outcome.get_future();
        entry.worker = std::jthread([this, id, options, outcome = std::move(outcome)](std::stop_token stop) mutable {
            flowd::DownloadProgress last;
            bool initialized = false;
            auto result = flowd::download(options, [stop] { return stop.stop_requested(); }, [&](const flowd::DownloadProgress& p) {
                last = p;
                initialized = true;
                QMetaObject::invokeMethod(this, [this, id, p] {
                    auto it = tasks_.find(id);
                    if (it == tasks_.end() || it->second.task.state != DownloadTaskState::Running)
                        return;
                    auto& row = it->second.task;
                    row.received = p.received;
                    row.total = p.total;
                    row.checkpointed = p.checkpointed;
                    emit progress(row, p.bytesPerSecond.value_or(0.0));
                }, Qt::QueuedConnection);
            });
            const auto state = result.status == flowd::DownloadStatus::Completed ? "completed" :
                result.status == flowd::DownloadStatus::Cancelled ? "paused" : "failed";
            // Backend messages and paths can contain sensitive data; log the typed error instead.
            const auto level = result.status == flowd::DownloadStatus::Failed ? spdlog::level::warn : spdlog::level::info;
            spdlog::log(level, "download [{}] GUI {}: error={} received_bytes={} total_bytes={} checkpointed_bytes={}",
                        options.logId, state, result.error ? errorName(result.error->code) : "none",
                        last.received, last.total, last.checkpointed);
            if (!initialized)
                last.total = -2; // no backend progress; retain the last known history values
            outcome.set_value({std::move(result), last});
            QMetaObject::invokeMethod(this, [this, id] {
                auto it = tasks_.find(id);
                if (it == tasks_.end() || !it->second.worker.joinable())
                    return;
                auto& completed = it->second;
                completed.worker.join();
                const auto& [result, last] = completed.outcome.get();
                finish(id, result, last);
            }, Qt::QueuedConnection);
        });
        task.state = DownloadTaskState::Running;
    } catch (const std::exception& error) {
        task.state = DownloadTaskState::Failed;
        task.error = QString::fromUtf8(error.what());
        spdlog::warn("download [{}] GUI failed to start the download worker", logId);
    }
    save(task);
    emit changed(task);
}

void DownloadTaskController::finish(const QString& id, const flowd::DownloadResult& result, const flowd::DownloadProgress& last)
{
    auto& entry = tasks_.at(id);
    apply(entry, result, last);
    save(entry.task);
    emit changed(entry.task);
    if (entry.task.state == DownloadTaskState::Completed)
        emit completed(entry.task);
}

void DownloadTaskController::apply(Entry& entry, const flowd::DownloadResult& result, const flowd::DownloadProgress& last)
{
    auto& task = entry.task;
    if (last.total != -2) {
        task.total = last.total;
        task.checkpointed = last.checkpointed;
    }
    task.error.clear();
    if (result.status == flowd::DownloadStatus::Completed) {
        task.state = DownloadTaskState::Completed;
        task.received = last.received;
        task.files = result.files;
    } else {
        task.received = task.checkpointed;
        task.state = result.status == flowd::DownloadStatus::Cancelled ? DownloadTaskState::Paused : DownloadTaskState::Failed;
        if (task.state == DownloadTaskState::Failed)
            task.error = result.error->message;
    }
}

void DownloadTaskController::save(const DownloadTaskRecord& task)
{
    if (!history_.store(task))
        emit persistenceError(history_.error());
}
