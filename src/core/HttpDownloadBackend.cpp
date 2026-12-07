#include "core/HttpDownloadBackend.h"
#include "core/DownloadErrorHelpers.h"
#include "core/HttpResumeCheckpoint.h"
#include "core/HttpTransferClient.h"
#include "core/PartialDownloadFile.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLockFile>
#include <QRegularExpression>
#include <QScopeGuard>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <limits>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

namespace flowd {
namespace {

using namespace detail;
using Clock = std::chrono::steady_clock;
constexpr qint64 preferredBlockSize = 16 * MiB;
constexpr qint64 maxBlockSize = 256 * MiB;
constexpr auto progressInterval = std::chrono::milliseconds(500);

qint64 automaticBlockSize(qint64 total, int workers)
{
    // Aim for at least two rounds of work on smaller transfers while avoiding
    // tiny requests on large files. Round down in whole MiB so offsets stay aligned.
    const auto preferred = std::clamp<qint64>((total / (qint64{2} * workers) / MiB) * MiB, MiB, preferredBlockSize);
    // Only exceed the preferred limit when needed to fit the checkpoint bitmap.
    constexpr qint64 bytesPerBitmapMiB = maxCheckpointBlocks * MiB;
    const auto minimum = (1 + (total - 1) / bytesPerBitmapMiB) * MiB;
    return std::clamp(minimum, preferred, maxBlockSize);
}

bool isSidecarName(const QString& name)
{
    return name.endsWith(u".flowd.part", Qt::CaseInsensitive) || name.endsWith(u".flowd.json", Qt::CaseInsensitive) ||
           name.endsWith(u".flowd.lock", Qt::CaseInsensitive);
}

bool exists(const QString& path)
{
    const QFileInfo info(path);
    return info.exists() || info.isSymLink();
}

DownloadExpected<void> removeSidecar(const QString& path)
{
    if (exists(path) && !QFile::remove(path))
        return fail(DownloadErrorCode::StorageIo, QString{"Cannot remove %1"}.arg(path));
    return {};
}

bool stopRequested(const CancellationCheck& cancelled)
{
    return cancelled && cancelled();
}

class DownloadProgressReporter {
public:
    explicit DownloadProgressReporter(const ProgressCallback& callback) : callback_(callback) {}

    void start(qint64 total, qint64 saved, bool resumable)
    {
        received_ = saved;
        total_ = total;
        checkpointed_ = saved;
        resumable_ = resumable;
        notify(true);
    }

    void add(qint64 bytes)
    {
        if (!callback_)
            return;
        {
            // Pair the byte count and timestamp across workers without holding the lock during output.
            std::lock_guard lock(sampleMutex_);
            lastData_ = Clock::now();
            received_ += bytes;
            if (!previousSample_) {
                // The first buffer is already available at the start of the measurement.
                previousSample_ = Sample{lastData_, received_};
                return;
            }
            if (!sampleDue())
                return;
        }
        notify(false);
    }

    void finalCheckpoint() { notify(true); }

    void checkpoint(qint64 bytes) { checkpointed_.fetch_add(bytes, std::memory_order_relaxed); }

    void finish(qint64 total)
    {
        total_ = total;
        notify(true);
    }

private:
    struct Sample {
        Clock::time_point at;
        qint64 received;
    };

    bool sampleDue() const
    {
        return previousSample_ && lastData_ - previousSample_->at >= progressInterval;
    }

    void notify(bool force)
    {
        if (!callback_)
            return;
        std::unique_lock notifyLock(notifyMutex_, std::defer_lock);
        if (force)
            notifyLock.lock();
        else if (!notifyLock.try_lock())
            return;

        DownloadProgress progress;
        {
            std::lock_guard lock(sampleMutex_);
            if (!force && !sampleDue())
                return;
            if (previousSample_ && received_ > previousSample_->received && lastData_ > previousSample_->at) {
                const auto seconds = std::chrono::duration<double>(lastData_ - previousSample_->at).count();
                bytesPerSecond_ = static_cast<double>(received_ - previousSample_->received) / seconds;
                previousSample_ = Sample{lastData_, received_};
            }
            progress = {received_, total_, checkpointed_.load(std::memory_order_relaxed), resumable_, bytesPerSecond_};
        }
        callback_(progress);
    }

    const ProgressCallback& callback_;
    std::mutex notifyMutex_;
    std::mutex sampleMutex_;
    Clock::time_point lastData_{};
    std::optional<Sample> previousSample_;
    std::optional<double> bytesPerSecond_;
    qint64 received_ = 0;
    std::atomic<qint64> checkpointed_ = 0;
    qint64 total_ = -1;
    bool resumable_ = false;
};

DownloadExpected<void> downloadRangesInParallel(PartialDownloadFile& file, FileWriteMode writer,
                                                const HttpResourceInfo& remote, HttpResumeCheckpoint& checkpoint,
                                                const QString& state, int workerCount, const CancellationCheck& cancelled,
                                                DownloadProgressReporter& progress, std::uint64_t logId,
                                                const HttpRequestHeaders& headers, const QUrl& source)
{
    const auto alreadyDone = checkpoint.completedBytes();
    progress.start(remote.size, alreadyDone, true);
    if (alreadyDone == remote.size)
        return {};

    std::atomic<bool> stop = false;
    const CancellationCheck abort = [&] { return stop.load(std::memory_order_relaxed) || stopRequested(cancelled); };
    std::mutex mutex;
    std::optional<DownloadError> failure;
    std::optional<DownloadError> durabilityFailure;
    qint64 next = 0;
    std::vector<qint64> pending;
    auto lastSave = Clock::now();
    qint64 saved = alreadyDone;
    auto commit = [&]() -> DownloadExpected<void> {
        if (pending.empty())
            return {};
        // All pending block writers have already finished and synchronized any mapped pages.
        if (auto synced = file.sync(); !synced)
            return synced;
        qint64 bytes = 0;
        for (const auto index : pending) {
            checkpoint.mark(index);
            bytes += checkpoint.block(index).length;
        }
        if (auto stored = checkpoint.save(state); !stored)
            return stored;
        progress.checkpoint(bytes);
        saved += bytes;
        pending.clear();
        lastSave = Clock::now();
        return {};
    };
    auto save = [&] {
        if (durabilityFailure)
            return;
        try {
            if (auto result = commit(); !result)
                durabilityFailure = std::move(result.error());
        } catch (const std::exception& error) {
            durabilityFailure = internalError(error);
        } catch (...) {
            durabilityFailure = DownloadError{DownloadErrorCode::Internal, "Unknown error committing a checkpoint"};
        }
        if (durabilityFailure) {
            // The in-memory bitmap may have advanced. Never retry a failed durability operation.
            pending.clear();
            stop.store(true, std::memory_order_relaxed);
        }
    };
    auto recordFailure = [&](DownloadError error) {
        if (error.code == DownloadErrorCode::Cancelled)
            return; // A sibling's cancellation must not hide the initiating error.
        std::lock_guard lock(mutex);
        if (!failure)
            failure = std::move(error);
        stop.store(true, std::memory_order_relaxed);
    };
    auto transfer = [&](HttpTransferClient& http, DownloadBlock block) -> DownloadExpected<void> {
        auto sink = BlockWriter::open(file, block, writer);
        if (!sink)
            return std::unexpected(std::move(sink.error()));
        auto received = http.fetchRange(remote, block, [&](QByteArrayView data) -> DownloadExpected<void> {
            progress.add(data.size());
            return sink->write(data);
        });
        if (!received)
            return received;
        return sink->finish();
    };
    auto worker = [&] {
        try {
            HttpTransferClient http(abort, logId, headers, source);
            while (!abort()) {
                qint64 index;
                {
                    std::lock_guard lock(mutex);
                    if (abort())
                        break;
                    while (next < checkpoint.count() && checkpoint.contains(next))
                        ++next;
                    if (next == checkpoint.count())
                        break;
                    index = next++;
                }
                if (auto transferred = transfer(http, checkpoint.block(index)); !transferred) {
                    recordFailure(std::move(transferred.error()));
                    break;
                }
                {
                    std::lock_guard lock(mutex);
                    if (durabilityFailure)
                        break;
                    pending.push_back(index);
                    if (!abort() && (pending.size() >= static_cast<size_t>(std::min(8, workerCount)) ||
                                     Clock::now() - lastSave >= std::chrono::seconds(1)))
                        save();
                }
            }
        } catch (const std::exception& error) {
            recordFailure(internalError(error));
        } catch (...) {
            recordFailure({DownloadErrorCode::Internal, "Unknown error in HTTP worker"});
        }
    };

    std::vector<std::jthread> threads;
    const auto count = std::min<qint64>(workerCount, checkpoint.count());
    threads.reserve(static_cast<size_t>(count));
    try {
        for (qint64 i = 0; i < count; ++i)
            threads.emplace_back(worker);
    } catch (const std::exception& error) {
        recordFailure(internalError(error));
    } catch (...) {
        recordFailure({DownloadErrorCode::Internal, "Could not start HTTP worker"});
    }
    for (auto& thread : threads)
        thread.join();
    save();
    const bool cancelledNow = stopRequested(cancelled);
    if (failure || durabilityFailure || cancelledNow)
        progress.finalCheckpoint();
    if (durabilityFailure)
        return std::unexpected(std::move(*durabilityFailure));
    if (failure)
        return std::unexpected(std::move(*failure));
    if (cancelledNow)
        return cancelledDownload();
    if (saved != remote.size)
        return fail(DownloadErrorCode::Internal, "Some download blocks are missing");
    return {};
}

DownloadExpected<qint64> downloadSequentially(PartialDownloadFile& file, HttpTransferClient& http,
                                               const HttpResourceInfo& remote, const DownloadOptions& options,
                                               DownloadProgressReporter& progress)
{
    qint64 position = 0;
    qint64 total = -1;
    qint64 blockEnd = 0;
    FileWriteMode writer = options.http.writer;
    // A single response does not benefit from smaller HTTP ranges; this only caps the write view.
    const auto blockSize = options.http.blockSize.value_or(preferredBlockSize);
    std::optional<BlockWriter> sink;
    QByteArray streamBuffer;
    bool started = false;
    auto received = http.streamResource(remote.url, [&](qint64 size) -> DownloadExpected<void> {
        total = size;
        if (size >= 0) {
            const auto allocated = file.allocate(size);
            if (!allocated)
                return std::unexpected(allocated.error());
            if (!*allocated)
                writer = FileWriteMode::Positional;
        }
        progress.start(size, 0, false);
        started = true;
        return {};
    }, [&](QByteArrayView data) -> DownloadExpected<void> {
        progress.add(data.size());
        while (!data.isEmpty()) {
            if (total < 0) {
                const auto size = std::min<qsizetype>(data.size(), MiB - streamBuffer.size());
                if (size > std::numeric_limits<qint64>::max() - position)
                    return fail(DownloadErrorCode::InvalidResponse, "Stream exceeds supported file size");
                streamBuffer.append(data.data(), size);
                data = data.sliced(size);
                position += size;
                if (streamBuffer.size() == MiB) {
                    if (auto written = file.write(position - streamBuffer.size(), streamBuffer); !written)
                        return written;
                    streamBuffer.resize(0);
                }
                continue;
            }
            if (!sink) {
                const auto size = std::min<qint64>(blockSize, total - position);
                auto opened = BlockWriter::open(file, DownloadBlock{position, size}, writer);
                if (!opened)
                    return std::unexpected(std::move(opened.error()));
                sink.emplace(std::move(*opened));
                blockEnd = position + size;
            }
            const auto size = static_cast<qsizetype>(std::min<qint64>(data.size(), blockEnd - position));
            if (auto written = sink->write(data.first(size)); !written)
                return written;
            data = data.sliced(size);
            position += size;
            if (position == blockEnd) {
                if (auto finished = sink->finish(); !finished)
                    return finished;
                sink.reset();
            }
        }
        return {};
    });
    if (!received) {
        if (started)
            progress.finalCheckpoint(); // Include bytes since the last throttled progress notification.
        return received;
    }
    if (!streamBuffer.isEmpty()) {
        if (auto written = file.write(position - streamBuffer.size(), streamBuffer); !written)
            return std::unexpected(std::move(written.error()));
    }
    return received;
}

QString suggestedFileName(const QUrl& url)
{
    auto name = url.path(QUrl::FullyEncoded).section(u'/', -1);
    name = QUrl::fromPercentEncoding(name.toLatin1());
    static const QRegularExpression invalid(R"([<>:"/\\|?*\x00-\x1f])");
    static const QRegularExpression devices(R"(^(CON|PRN|AUX|NUL|COM[0-9¹²³]|LPT[0-9¹²³])(?:\.|$))",
                                            QRegularExpression::CaseInsensitiveOption);
    name.replace(invalid, "_");
    name = name.trimmed();
    while (name.endsWith(u'.') || name.endsWith(u' '))
        name.chop(1);
    if (name.isEmpty() || name.toUtf8().size() > 180 || isSidecarName(name) || devices.match(name).hasMatch())
        return "download.bin";
    return name;
}

QUrl sourceUrl(const DownloadOptions& options)
{
    return QUrl(QString::fromStdString(options.source), QUrl::StrictMode).adjusted(QUrl::RemoveFragment);
}

} // namespace

DownloadExpected<PreparedDownload> detail::prepareHttpDownload(const DownloadOptions& options)
{
    const auto requested = sourceUrl(options);
    if (!isHttpUrl(requested))
        return fail(DownloadErrorCode::InvalidRequest, "Please provide a valid HTTP or HTTPS URL");
    const auto blockSize = options.http.blockSize;
    if (options.workers < 1)
        return fail(DownloadErrorCode::InvalidRequest, "At least one worker is required");
    if (blockSize && (*blockSize < MiB || *blockSize > maxBlockSize || *blockSize % MiB != 0))
        return fail(DownloadErrorCode::InvalidRequest, "An explicit block size must be 1–256 MiB");
    auto path = options.destination.path;
    if (options.destination.kind == DestinationKind::Directory)
        path = QDir(path).filePath(suggestedFileName(requested));
    else if (options.destination.kind == DestinationKind::Automatic)
        path = suggestedFileName(requested);
    const QFileInfo destination(path);
    const auto parent = QFileInfo(destination.absolutePath()).canonicalFilePath();
    if (path.isEmpty() || parent.isEmpty() || !QFileInfo(parent).isDir() || destination.fileName().isEmpty())
        return fail(DownloadErrorCode::InvalidRequest, "Choose an output file in an existing directory");
    const auto name = destination.fileName();
    if (isSidecarName(name))
        return fail(DownloadErrorCode::InvalidRequest, "The output name conflicts with a FlowD sidecar suffix");
#ifdef Q_OS_WIN
    if (name.endsWith(u'.') || name.endsWith(u' ') || name.contains(u':') || name.contains(u'\0'))
        return fail(DownloadErrorCode::InvalidRequest, "Invalid Windows output filename");
#endif
    return PreparedDownload{"http", {QDir(parent).filePath(name), DestinationKind::File}};
}

DownloadExpected<QStringList> detail::runHttpDownload(const DownloadOptions& options, const DownloadDestination& destination,
                                                      const CancellationCheck& cancelled, const ProgressCallback& report)
{
    const auto requested = sourceUrl(options);
    const auto& output = destination.path;
    const auto partial = output + ".flowd.part";
    const auto state = output + ".flowd.json";
    QLockFile lock(output + ".flowd.lock");
    lock.setStaleLockTime(0);
    if (!lock.tryLock()) {
        if (lock.error() == QLockFile::LockFailedError)
            return fail(DownloadErrorCode::DestinationBusy, QString{"Cannot lock output (another transfer may own it): %1"}.arg(output));
        return fail(DownloadErrorCode::StorageIo, QString{"Cannot create output lock: %1"}.arg(output));
    }
    if (exists(output))
        return fail(DownloadErrorCode::DestinationExists,
                    QString{"Output already exists; it will not be overwritten: %1"}.arg(output));
    if (stopRequested(cancelled))
        return cancelledDownload();
    HttpTransferClient http(cancelled, options.logId, options.http.headers, requested);
    const auto remote = http.probeResource(requested);
    if (!remote)
        return std::unexpected(remote.error());
    const bool resumable = !remote->etag.isEmpty();
    if (options.logId)
        spdlog::debug("download [{}] HTTP mode={} probe_total={}", options.logId,
                      resumable ? "ranges" : "stream", remote->size);
    if (options.restart) {
        // Delete state first. No failure between these calls can leave an old bitmap over new data.
        if (auto removed = removeSidecar(state); !removed)
            return std::unexpected(std::move(removed.error()));
        if (auto removed = removeSidecar(partial); !removed)
            return std::unexpected(std::move(removed.error()));
    }
    bool hasPart = exists(partial);
    const bool hasState = exists(state);
    if (hasPart && !hasState) {
        // Non-resumable transfers never create a checkpoint. A leftover part is
        // therefore disposable state from an interrupted full-stream download;
        // discard it so retrying a GUI task or CLI command starts cleanly.
        if (auto removed = removeSidecar(partial); !removed)
            return std::unexpected(std::move(removed.error()));
        hasPart = false;
    }
    if (hasPart != hasState || (hasState && !resumable))
        return fail(DownloadErrorCode::InvalidCheckpoint, "Cannot safely resume this partial download; use --restart");

    DownloadProgressReporter progress(report);
    qint64 size = remote->size;
    bool created = false;
    auto cleanup = qScopeGuard([&] {
        if (created && !exists(state))
            QFile::remove(partial);
    });
    {
        if (resumable) {
            auto checkpoint = hasState ? HttpResumeCheckpoint::load(state, requested, *remote)
                : HttpResumeCheckpoint::create(requested, *remote,
                    options.http.blockSize.value_or(automaticBlockSize(remote->size, options.workers)));
            if (!checkpoint)
                return std::unexpected(std::move(checkpoint.error()));
            auto file = PartialDownloadFile::open(partial, !hasPart);
            if (!file)
                return std::unexpected(std::move(file.error()));
            created = !hasPart;
            // A logical resize is not a physical reservation. Fall back to positioned I/O when necessary.
            auto writer = options.http.writer;
            if (hasPart) {
                const auto length = file->size();
                if (!length)
                    return std::unexpected(length.error());
                if (*length != remote->size)
                    return fail(DownloadErrorCode::InvalidCheckpoint, "Partial file has the wrong length; use --restart");
                if (writer == FileWriteMode::Mapped) {
                    const auto reserved = file->reserveExisting(remote->size);
                    if (!reserved)
                        return std::unexpected(reserved.error());
                    if (!*reserved)
                        writer = FileWriteMode::Positional;
                }
            } else {
                const auto allocated = file->allocate(remote->size);
                if (!allocated)
                    return std::unexpected(allocated.error());
                if (!*allocated)
                    writer = FileWriteMode::Positional;
                if (auto synced = file->sync(); !synced)
                    return std::unexpected(std::move(synced.error()));
                if (auto stored = checkpoint->save(state); !stored)
                    return std::unexpected(std::move(stored.error()));
            }
            if (auto transferred = downloadRangesInParallel(*file, writer, *remote, *checkpoint, state,
                                                            options.workers, cancelled, progress, options.logId,
                                                            options.http.headers, requested);
                !transferred)
                return std::unexpected(std::move(transferred.error()));
        } else {
            auto file = PartialDownloadFile::open(partial, true);
            if (!file)
                return std::unexpected(std::move(file.error()));
            created = true;
            const auto transferred = downloadSequentially(*file, http, *remote, options, progress);
            if (!transferred)
                return std::unexpected(transferred.error());
            size = *transferred;
            if (auto synced = file->sync(); !synced)
                return std::unexpected(std::move(synced.error()));
        }
    } // Close the file before publishing it (required on Windows).
    if (stopRequested(cancelled))
        return cancelledDownload();
    progress.finish(size);
    if (options.logId)
        spdlog::debug("download [{}] publishing {} bytes", options.logId, size);
    if (auto published = publish(partial, output); !published)
        return std::unexpected(std::move(published.error()));
    cleanup.dismiss();
    if (resumable)
        QFile::remove(state); // Completed output is authoritative; a stale sidecar is harmless.
    return QStringList{output};
}

} // namespace flowd
