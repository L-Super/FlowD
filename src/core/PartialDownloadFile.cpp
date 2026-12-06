#include "core/PartialDownloadFile.h"
#include "core/DownloadErrorHelpers.h"

#include <QFile>
#include <QFileInfo>
#include <QStorageInfo>

#include <algorithm>
#include <cerrno>
#include <cstring>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef Q_OS_LINUX
#include <sys/syscall.h>
#endif
#endif

#include <mio/mmap.hpp>

namespace flowd::detail {
namespace {

std::unexpected<DownloadError> ioError(const QString& operation)
{
#ifdef Q_OS_WIN
    const auto error = GetLastError();
    const auto code = error == ERROR_DISK_FULL || error == ERROR_HANDLE_DISK_FULL ? DownloadErrorCode::DiskFull
                                                                                 : DownloadErrorCode::StorageIo;
    return fail(code, QString{"%1 (Windows error %2)"}.arg(operation).arg(error));
#else
    const auto error = errno;
    const auto code = error == ENOSPC || error == EDQUOT ? DownloadErrorCode::DiskFull : DownloadErrorCode::StorageIo;
    return fail(code, QString{"%1: %2"}.arg(operation, QString::fromLocal8Bit(std::strerror(error))));
#endif
}

constexpr qsizetype bufferSize = 1024 * 1024;

} // namespace

struct PartialDownloadFile::Native {
#ifdef Q_OS_WIN
    HANDLE fd = INVALID_HANDLE_VALUE;
    ~Native() { if (fd != INVALID_HANDLE_VALUE) CloseHandle(fd); }
#else
    int fd = -1;
    ~Native() { if (fd >= 0) ::close(fd); }
#endif
};

PartialDownloadFile::PartialDownloadFile(const QString& path) : native_(std::make_unique<Native>()), path_(path) {}
PartialDownloadFile::PartialDownloadFile(PartialDownloadFile&&) noexcept = default;

DownloadExpected<PartialDownloadFile> PartialDownloadFile::open(const QString& path, bool create)
{
    PartialDownloadFile file(path);
#ifdef Q_OS_WIN
    file.native_->fd = CreateFileW(reinterpret_cast<LPCWSTR>(path.utf16()), GENERIC_READ | GENERIC_WRITE,
                              FILE_SHARE_READ, nullptr, create ? CREATE_NEW : OPEN_EXISTING,
                              FILE_FLAG_OVERLAPPED | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file.native_->fd == INVALID_HANDLE_VALUE)
        return ioError(QString{"Cannot open %1"}.arg(path));
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(file.native_->fd, &info))
        return ioError("Cannot inspect partial file");
    if ((info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) || info.nNumberOfLinks != 1)
        return fail(DownloadErrorCode::StorageIo, "Partial path must be a regular file without additional links");
#else
    static_assert(sizeof(off_t) >= sizeof(qint64));
    file.native_->fd = ::open(QFile::encodeName(path).constData(),
                        O_RDWR | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK | (create ? O_CREAT | O_EXCL : 0), 0600);
    if (file.native_->fd < 0)
        return ioError(QString{"Cannot open %1"}.arg(path));
    struct stat info{};
    if (::fstat(file.native_->fd, &info) != 0)
        return ioError("Cannot inspect partial file");
    if (!S_ISREG(info.st_mode) || info.st_nlink != 1)
        return fail(DownloadErrorCode::StorageIo, "Partial path must be a regular file without additional links");
#endif
    return file;
}

PartialDownloadFile::~PartialDownloadFile() = default;

DownloadExpected<qint64> PartialDownloadFile::size() const
{
#ifdef Q_OS_WIN
    LARGE_INTEGER value{};
    if (!GetFileSizeEx(native_->fd, &value))
        return ioError("Cannot inspect partial file size");
    return value.QuadPart;
#else
    struct stat info{};
    if (::fstat(native_->fd, &info) != 0)
        return ioError("Cannot inspect partial file size");
    return info.st_size;
#endif
}

DownloadExpected<bool> PartialDownloadFile::reserveExisting(qint64 size)
{
#ifdef Q_OS_WIN
    FILE_ALLOCATION_INFO allocation{};
    allocation.AllocationSize.QuadPart = size;
    if (!SetFileInformationByHandle(native_->fd, FileAllocationInfo, &allocation, sizeof(allocation))) {
        const auto error = GetLastError();
        if (error == ERROR_INVALID_FUNCTION || error == ERROR_NOT_SUPPORTED)
            return false;
        return ioError("Cannot reserve disk space");
    }
    BY_HANDLE_FILE_INFORMATION attributes{};
    // Sparse/compressed files can still need space allocation despite their logical length.
    if (!GetFileInformationByHandle(native_->fd, &attributes))
        return ioError("Cannot inspect partial file allocation");
    return (attributes.dwFileAttributes & (FILE_ATTRIBUTE_SPARSE_FILE | FILE_ATTRIBUTE_COMPRESSED)) == 0;
#elif defined(Q_OS_MACOS)
    fstore_t store{};
    store.fst_flags = F_ALLOCATEALL;
    // F_PEOFPOSMODE allocates beyond the physical end. Only use it on a fresh file;
    // existing files may be sparse or user-modified, so resume using positional I/O.
    const auto currentSize = this->size();
    if (!currentSize)
        return std::unexpected(currentSize.error());
    if (*currentSize != 0)
        return false;
    store.fst_posmode = F_PEOFPOSMODE;
    store.fst_length = size;
    if (::fcntl(native_->fd, F_PREALLOCATE, &store) == 0)
        return true;
    if (errno == ENOTSUP || errno == EINVAL)
        return false;
    return ioError("Cannot reserve disk space");
#elif defined(Q_OS_LINUX)
    int error;
    do {
        error = ::posix_fallocate(native_->fd, 0, size);
    } while (error == EINTR);
    if (error == 0)
        return true;
    if (error == EOPNOTSUPP || error == ENOSYS)
        return false;
    errno = error;
    return ioError("Cannot reserve disk space");
#else
    Q_UNUSED(size);
    return false;
#endif
}

DownloadExpected<bool> PartialDownloadFile::allocate(qint64 size)
{
    if (size <= 0)
        return true;
    const auto free = QStorageInfo(QFileInfo(path_).absolutePath()).bytesAvailable();
    if (free >= 0 && free < size)
        return fail(DownloadErrorCode::DiskFull, "Not enough free space for the download");
    const auto reserved = reserveExisting(size);
    if (!reserved)
        return std::unexpected(reserved.error());
#ifdef Q_OS_WIN
    FILE_END_OF_FILE_INFO end{};
    end.EndOfFile.QuadPart = size;
    if (!SetFileInformationByHandle(native_->fd, FileEndOfFileInfo, &end, sizeof(end)))
        return ioError("Cannot size partial file");
#else
    if (::ftruncate(native_->fd, size) != 0)
        return ioError("Cannot size partial file");
#endif
    return reserved;
}

DownloadExpected<void> PartialDownloadFile::sync()
{
#ifdef Q_OS_WIN
    if (!FlushFileBuffers(native_->fd))
        return ioError("Cannot flush downloaded data");
#else
    int result;
#ifdef Q_OS_MACOS
    do {
        result = ::fcntl(native_->fd, F_FULLFSYNC);
    } while (result == -1 && errno == EINTR);
    if (result == 0)
        return {};
    if (errno != EINVAL && errno != ENOTSUP)
        return ioError("Cannot flush downloaded data");
#endif
    do {
        result = ::fsync(native_->fd);
    } while (result == -1 && errno == EINTR);
    if (result == -1)
        return ioError("Cannot flush downloaded data");
#endif
    return {};
}

DownloadExpected<void> PartialDownloadFile::write(qint64 offset, QByteArrayView bytes)
{
    while (!bytes.isEmpty()) {
#ifdef Q_OS_WIN
        OVERLAPPED operation{};
        operation.Offset = static_cast<DWORD>(offset);
        operation.OffsetHigh = static_cast<DWORD>(static_cast<quint64>(offset) >> 32);
        const auto event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!event)
            return ioError("Cannot create write event");
        operation.hEvent = event;
        DWORD count = 0;
        const auto requested = static_cast<DWORD>(bytes.size());
        bool ok = WriteFile(native_->fd, bytes.data(), requested, &count, &operation) != 0;
        if (!ok && GetLastError() == ERROR_IO_PENDING)
            ok = GetOverlappedResult(native_->fd, &operation, &count, TRUE) != 0;
        const auto error = GetLastError();
        CloseHandle(event);
        if (!ok) {
            SetLastError(error);
            return ioError("Cannot write downloaded data");
        }
#else
        const auto count = ::pwrite(native_->fd, bytes.data(), static_cast<size_t>(bytes.size()), offset);
        if (count < 0 && errno == EINTR)
            continue;
        if (count < 0)
            return ioError("Cannot write downloaded data");
#endif
        if (count == 0)
            return fail(DownloadErrorCode::StorageIo, "Partial file write made no progress");
        offset += count;
        bytes = bytes.sliced(static_cast<qsizetype>(count));
    }
    return {};
}

struct BlockWriter::Mapping {
    mio::mmap_sink view;
    // Explicitly flush only fully received blocks; the bitmap is updated after PartialDownloadFile::sync().
    ~Mapping() { view.unmap(); }
};

BlockWriter::BlockWriter(PartialDownloadFile& file, DownloadBlock block) : file_(file), block_(block) {}
BlockWriter::BlockWriter(BlockWriter&&) noexcept = default;

DownloadExpected<BlockWriter> BlockWriter::open(PartialDownloadFile& file, DownloadBlock block, FileWriteMode mode)
{
    BlockWriter sink(file, block);
    if (mode == FileWriteMode::Mapped && block.length > 0) {
        sink.mapping_ = std::make_unique<Mapping>();
        std::error_code error;
        sink.mapping_->view.map(file.native_->fd, static_cast<std::uint64_t>(block.offset),
                                static_cast<std::size_t>(block.length), error);
        if (error)
            return fail(DownloadErrorCode::StorageIo, QString{"Cannot map block; try --writer positional: %1"}
                              .arg(QString::fromLocal8Bit(error.message().c_str())));
    } else if (block.length != 0) {
        sink.buffer_.reserve(static_cast<qsizetype>(std::min<qint64>(bufferSize, block.length)));
    }
    return sink;
}

BlockWriter::~BlockWriter() = default;

DownloadExpected<void> BlockWriter::write(QByteArrayView data)
{
    if (data.size() > block_.length - written_)
        return fail(DownloadErrorCode::StorageIo, "Write would exceed the output block");
    if (mapping_) {
        std::memcpy(mapping_->view.data() + written_, data.data(), static_cast<size_t>(data.size()));
        written_ += data.size();
        return {};
    }
    while (!data.isEmpty()) {
        const auto count = std::min(data.size(), bufferSize - buffer_.size());
        buffer_.append(data.data(), count);
        written_ += count;
        data = data.sliced(count);
        if (buffer_.size() == bufferSize) {
            if (auto written = file_.write(block_.offset + written_ - buffer_.size(), buffer_); !written)
                return written;
            buffer_.resize(0);
        }
    }
    return {};
}

DownloadExpected<void> BlockWriter::finish()
{
    if (written_ != block_.length)
        return fail(DownloadErrorCode::StorageIo, "Cannot commit an incomplete block");
    if (mapping_) {
        // mio also flushes the underlying file handle here on Windows.
        std::error_code error;
        do {
            mapping_->view.sync(error);
        } while (error == std::errc::interrupted);
        if (error)
            return fail(DownloadErrorCode::StorageIo,
                        QString{"Cannot flush mapped block: %1"}.arg(QString::fromLocal8Bit(error.message().c_str())));
    } else if (!buffer_.isEmpty()) {
        if (auto written = file_.write(block_.offset + written_ - buffer_.size(), buffer_); !written)
            return written;
        buffer_.resize(0);
    }
    return {};
}

DownloadExpected<void> syncParent(const QString& path)
{
#ifndef Q_OS_WIN
    const auto parent = QFile::encodeName(QFileInfo(path).absolutePath());
    const auto fd = ::open(parent.constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0)
        return ioError("Cannot open output directory for sync");
    int result;
    do {
        result = ::fsync(fd);
    } while (result != 0 && errno == EINTR);
    const int error = errno;
    ::close(fd);
    if (result != 0 && error != EINVAL && error != ENOTSUP) {
        errno = error;
        return ioError("Cannot sync output directory");
    }
#else
    Q_UNUSED(path);
#endif
    return {};
}

DownloadExpected<void> publish(const QString& partial, const QString& output)
{
#ifdef Q_OS_WIN
    if (!MoveFileExW(reinterpret_cast<LPCWSTR>(partial.utf16()), reinterpret_cast<LPCWSTR>(output.utf16()),
                     MOVEFILE_WRITE_THROUGH))
        return ioError("Cannot publish the final file without overwriting");
#else
    const auto from = QFile::encodeName(partial);
    const auto to = QFile::encodeName(output);
#if defined(Q_OS_LINUX) && defined(SYS_renameat2)
    constexpr unsigned noReplace = 1;
    if (::syscall(SYS_renameat2, AT_FDCWD, from.constData(), AT_FDCWD, to.constData(), noReplace) == 0) {
        return syncParent(output);
    }
    if (errno != EINVAL && errno != ENOSYS && errno != ENOTSUP)
        return ioError("Cannot publish the final file without overwriting");
#elif defined(Q_OS_MACOS)
    if (::renamex_np(from.constData(), to.constData(), RENAME_EXCL) == 0) {
        return syncParent(output);
    }
    if (errno != EINVAL && errno != ENOTSUP)
        return ioError("Cannot publish the final file without overwriting");
#endif
    if (::link(from.constData(), to.constData()) != 0)
        return ioError("Cannot publish the final file without overwriting");
    if (auto synced = syncParent(output); !synced)
        return synced;
    // The output already exists and is complete. A failed unlink just leaves a sidecar.
    if (::unlink(from.constData()) == 0)
        return syncParent(output);
#endif
    return {};
}

} // namespace flowd::detail
