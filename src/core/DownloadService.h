#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>

#include <cstdint>
#include <expected>
#include <functional>
#include <optional>
#include <string>

namespace flowd {

inline constexpr std::int64_t MiB = 1024 * 1024;
enum class FileWriteMode { Mapped, Positional };
enum class DownloadStatus { Completed, Cancelled, Failed };
enum class DestinationKind { Automatic, File, Directory };

enum class DownloadErrorCode {
    InvalidRequest,
    UnsupportedProtocol,
    Cancelled,
    DestinationBusy,
    DestinationExists,
    Network,
    Timeout,
    InvalidResponse,
    RemoteChanged,
    InvalidCheckpoint,
    CheckpointIo,
    DiskFull,
    StorageIo,
    Internal,
};

struct DownloadError {
    DownloadErrorCode code;
    QString message;
};

template<class T>
using DownloadExpected = std::expected<T, DownloadError>;

struct DownloadDestination {
    QString path; // Local path, not a URI.
    DestinationKind kind = DestinationKind::Automatic;
};

struct HttpRequestHeaders {
    QByteArray userAgent;
    QByteArray referer;
    QByteArray cookie;
};

struct HttpDownloadOptions {
    std::optional<std::int64_t> blockSize; // Explicit bytes; absent means automatic for HTTP ranges.
    FileWriteMode writer = FileWriteMode::Mapped;
    HttpRequestHeaders headers = {};
};

struct DownloadOptions {
    std::string source; // UTF-8 URI
    DownloadDestination destination;
    int workers = 8;
    bool restart = false;
    HttpDownloadOptions http;
    std::uint64_t logId = 0; // Nonzero correlates diagnostics for one GUI attempt without logging the URL.
};

struct DownloadProgress {
    std::int64_t received = 0;
    std::int64_t total = -1;
    std::int64_t checkpointed = 0;
    bool resumable = false;
    // Rate over the latest payload sample interval, across all workers. Absent until measured.
    std::optional<double> bytesPerSecond;
};

struct DownloadResult {
    DownloadStatus status;
    QStringList files;
    std::optional<DownloadError> error; // Set for Failed and Cancelled.
};

struct PreparedDownload {
    std::string protocol;
    DownloadDestination destination;
};

// No network I/O. Resolves the destination according to the selected protocol.
[[nodiscard]] DownloadExpected<PreparedDownload> prepareDownload(const DownloadOptions& options);

// The HTTP backend currently requires a live QCoreApplication. The call blocks;
// progress callbacks may run on any worker but are serialized within a download.
// Cancellation callbacks must be thread-safe, non-blocking and non-throwing.
using CancellationCheck = std::function<bool()>;
using ProgressCallback = std::function<void(const DownloadProgress&)>;
[[nodiscard]] DownloadResult download(const DownloadOptions& options, const CancellationCheck& cancelled = {},
                                      const ProgressCallback& report = {});

} // namespace flowd
