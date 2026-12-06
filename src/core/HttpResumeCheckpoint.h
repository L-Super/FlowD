#pragma once

#include "core/DownloadBlock.h"
#include "core/DownloadService.h"
#include "core/HttpResourceInfo.h"

#include <QString>

namespace flowd::detail {

// Bound the state file and memory even for absurdly large server-supplied lengths.
inline constexpr qint64 maxCheckpointBlocks = 8 * 1024 * 1024;

class HttpResumeCheckpoint {
public:
    [[nodiscard]] static DownloadExpected<HttpResumeCheckpoint> create(const QUrl& requested, const HttpResourceInfo& remote, qint64 blockSize);
    [[nodiscard]] static DownloadExpected<HttpResumeCheckpoint> load(const QString& path, const QUrl& requested, const HttpResourceInfo& remote);
    [[nodiscard]] DownloadExpected<void> save(const QString& path) const;
    qint64 count() const;
    DownloadBlock block(qint64 index) const;
    bool contains(qint64 index) const;
    void mark(qint64 index);
    qint64 completedBytes() const;

private:
    HttpResumeCheckpoint(const QUrl& requested, const HttpResourceInfo& remote, qint64 blockSize);

    QUrl requested_;
    HttpResourceInfo remote_;
    qint64 blockSize_;
    QByteArray bits_;
};

} // namespace flowd::detail
