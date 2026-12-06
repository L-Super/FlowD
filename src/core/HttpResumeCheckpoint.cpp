#include "core/HttpResumeCheckpoint.h"
#include "core/DownloadErrorHelpers.h"

#include "core/DownloadService.h"
#include "core/PartialDownloadFile.h"

#include <QFile>
#include <QFileInfo>
#include <QSaveFile>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <bit>
#include <charconv>
#include <cerrno>
#include <string_view>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <io.h>
#else
#include <unistd.h>
#ifdef Q_OS_MACOS
#include <fcntl.h>
#endif
#endif

namespace flowd::detail {
namespace {

std::string encoded(const QUrl& url)
{
    return url.toEncoded().toStdString();
}

std::unexpected<DownloadError> invalid()
{
    return fail(DownloadErrorCode::InvalidCheckpoint, "Invalid or incompatible checkpoint; use --restart to discard it");
}

DownloadExpected<void> flush(QSaveFile& file)
{
    if (!file.flush())
        return fail(DownloadErrorCode::CheckpointIo, QString{"Cannot flush checkpoint: %1"}.arg(file.errorString()));
    int result;
#ifdef Q_OS_WIN
    result = ::_commit(file.handle());
#else
#ifdef Q_OS_MACOS
    do {
        result = ::fcntl(file.handle(), F_FULLFSYNC);
    } while (result != 0 && errno == EINTR);
    if (result == 0)
        return {};
    if (errno != EINVAL && errno != ENOTSUP)
        return fail(DownloadErrorCode::CheckpointIo, "Cannot sync checkpoint to disk");
#endif
    do {
        result = ::fsync(file.handle());
    } while (result != 0 && errno == EINTR);
#endif
    if (result != 0)
        return fail(DownloadErrorCode::CheckpointIo, "Cannot sync checkpoint to disk");
    return {};
}

} // namespace

HttpResumeCheckpoint::HttpResumeCheckpoint(const QUrl& requested, const HttpResourceInfo& remote, qint64 blockSize)
    : requested_(requested), remote_(remote), blockSize_(blockSize)
{
}

DownloadExpected<HttpResumeCheckpoint> HttpResumeCheckpoint::create(const QUrl& requested, const HttpResourceInfo& remote, qint64 blockSize)
{
    if (remote.size <= 0 || remote.etag.isEmpty() || blockSize < MiB || blockSize > 256 * MiB || blockSize % MiB != 0)
        return invalid();
    HttpResumeCheckpoint checkpoint(requested, remote, blockSize);
    if (checkpoint.count() > maxCheckpointBlocks)
        return invalid();
    checkpoint.bits_.resize(static_cast<qsizetype>((checkpoint.count() + 7) / 8), '\0');
    return checkpoint;
}

DownloadExpected<HttpResumeCheckpoint> HttpResumeCheckpoint::load(const QString& path, const QUrl& requested, const HttpResourceInfo& remote)
{
    QFile file(path);
    const QFileInfo info(file);
    constexpr qint64 maxFile = 2 * MiB;
    if (info.isSymLink() || !info.isFile())
        return invalid();
    if (!file.open(QIODevice::ReadOnly))
        return fail(DownloadErrorCode::CheckpointIo, QString{"Cannot open checkpoint for reading: %1"}.arg(file.errorString()));
    if (file.size() > maxFile)
        return invalid();
    const auto data = file.read(maxFile + 1);
    if (file.error() != QFileDevice::NoError)
        return fail(DownloadErrorCode::CheckpointIo, QString{"Cannot read checkpoint: %1"}.arg(file.errorString()));
    if (data.size() > maxFile)
        return invalid();
    const auto obj = nlohmann::json::parse(data.begin(), data.end(), nullptr, false);
    if (!obj.is_object() || !obj.contains("version") || !obj["version"].is_number_integer() || obj["version"] != 1)
        return invalid();
    for (const char* key : {"blockSize", "url", "effectiveUrl", "etag", "size", "done"}) {
        const auto it = obj.find(key);
        if (it == obj.end() || !it->is_string())
            return invalid();
    }
    auto text = [&](const char* key) -> std::string_view { return obj[key].get_ref<const std::string&>(); };
    const auto block = text("blockSize");
    qint64 blockSize = 0;
    const auto [end, error] = std::from_chars(block.data(), block.data() + block.size(), blockSize);
    if (error != std::errc{} || end != block.data() + block.size())
        return invalid();
    if (text("url") != encoded(requested) || text("effectiveUrl") != encoded(remote.url) ||
        text("etag") != remote.etag.toBase64().toStdString() || text("size") != std::to_string(remote.size))
        return fail(DownloadErrorCode::RemoteChanged, "Remote file no longer matches the checkpoint; use --restart to download anew");
    auto checkpoint = create(requested, remote, blockSize);
    if (!checkpoint)
        return checkpoint;
    const auto done = text("done");
    const auto decoded = QByteArray::fromBase64Encoding(QByteArray(done.data(), static_cast<qsizetype>(done.size())),
                                                      QByteArray::AbortOnBase64DecodingErrors);
    if (!decoded || decoded.decoded.size() != checkpoint->bits_.size())
        return invalid();
    checkpoint->bits_ = decoded.decoded;
    const auto tail = checkpoint->count() % 8;
    if (tail != 0 && (static_cast<unsigned char>(checkpoint->bits_.back()) >> tail) != 0)
        return invalid();
    return checkpoint;
}

DownloadExpected<void> HttpResumeCheckpoint::save(const QString& path) const
{
    const nlohmann::json obj{
        {"version", 1},
        {"url", encoded(requested_)},
        {"effectiveUrl", encoded(remote_.url)},
        {"etag", remote_.etag.toBase64().toStdString()},
        {"size", std::to_string(remote_.size)},
        {"blockSize", std::to_string(blockSize_)},
        {"done", bits_.toBase64().toStdString()},
    };
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || !file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner))
        return fail(DownloadErrorCode::CheckpointIo, QString{"Cannot open checkpoint for writing: %1"}.arg(file.errorString()));
    const auto data = QByteArray::fromStdString(obj.dump());
    if (file.write(data) != data.size())
        return fail(DownloadErrorCode::CheckpointIo, QString{"Cannot write checkpoint: %1"}.arg(file.errorString()));
    if (auto synced = flush(file); !synced)
        return synced;
    if (!file.commit())
        return fail(DownloadErrorCode::CheckpointIo, QString{"Cannot replace checkpoint: %1"}.arg(file.errorString()));
    if (auto synced = syncParent(path); !synced)
        return fail(DownloadErrorCode::CheckpointIo, std::move(synced.error().message));
    return {};
}

qint64 HttpResumeCheckpoint::count() const
{
    return 1 + (remote_.size - 1) / blockSize_;
}

DownloadBlock HttpResumeCheckpoint::block(qint64 index) const
{
    const auto offset = index * blockSize_;
    return {offset, std::min(blockSize_, remote_.size - offset)};
}

bool HttpResumeCheckpoint::contains(qint64 index) const
{
    return (static_cast<unsigned char>(bits_[index / 8]) & (1u << (index % 8))) != 0;
}

void HttpResumeCheckpoint::mark(qint64 index)
{
    bits_[index / 8] = static_cast<char>(static_cast<unsigned char>(bits_[index / 8]) | (1u << (index % 8)));
}

qint64 HttpResumeCheckpoint::completedBytes() const
{
    qint64 blocks = 0;
    for (const char byte : bits_)
        blocks += std::popcount(static_cast<unsigned char>(byte));
    // Avoid signed overflow: the final logical block may be shorter than blockSize_.
    if (contains(count() - 1))
        return (blocks - 1) * blockSize_ + block(count() - 1).length;
    return blocks * blockSize_;
}

} // namespace flowd::detail
