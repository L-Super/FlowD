#pragma once

#include "core/DownloadBlock.h"
#include "core/DownloadService.h"

#include <QByteArray>
#include <memory>

namespace flowd::detail {

class PartialDownloadFile;

// A block owns its mapping/buffer; workers never share a seek position or overlap ranges.
class BlockWriter {
public:
    [[nodiscard]] static DownloadExpected<BlockWriter> open(PartialDownloadFile& file, DownloadBlock block, FileWriteMode mode);
    BlockWriter(BlockWriter&&) noexcept;
    ~BlockWriter();
    BlockWriter(const BlockWriter&) = delete;
    BlockWriter& operator=(const BlockWriter&) = delete;
    [[nodiscard]] DownloadExpected<void> write(QByteArrayView data);
    [[nodiscard]] DownloadExpected<void> finish();

private:
    BlockWriter(PartialDownloadFile& file, DownloadBlock block);

    PartialDownloadFile& file_;
    DownloadBlock block_;
    qint64 written_ = 0;
    QByteArray buffer_;
    struct Mapping;
    std::unique_ptr<Mapping> mapping_;
};

class PartialDownloadFile {
public:
    [[nodiscard]] static DownloadExpected<PartialDownloadFile> open(const QString& path, bool create);
    PartialDownloadFile(PartialDownloadFile&&) noexcept;
    ~PartialDownloadFile();
    PartialDownloadFile(const PartialDownloadFile&) = delete;
    PartialDownloadFile& operator=(const PartialDownloadFile&) = delete;
    [[nodiscard]] DownloadExpected<qint64> size() const;
    [[nodiscard]] DownloadExpected<bool> allocate(qint64 size);
    [[nodiscard]] DownloadExpected<bool> reserveExisting(qint64 size);
    [[nodiscard]] DownloadExpected<void> sync();
    [[nodiscard]] DownloadExpected<void> write(qint64 offset, QByteArrayView bytes);

private:
    explicit PartialDownloadFile(const QString& path);
    friend class BlockWriter;
    struct Native;
    std::unique_ptr<Native> native_;
    QString path_;
};

// Publish without ever overwriting an existing output or copying the partial file.
[[nodiscard]] DownloadExpected<void> publish(const QString& partial, const QString& output);
[[nodiscard]] DownloadExpected<void> syncParent(const QString& path);

} // namespace flowd::detail
