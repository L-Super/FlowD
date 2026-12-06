#include "core/HttpResumeCheckpoint.h"
#include "core/DownloadService.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QLockFile>
#include <QTemporaryDir>

#include <cstdio>

namespace {

int fail(const char* message)
{
    std::fprintf(stderr, "%s\n", message);
    return 1;
}

} // namespace

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir folder;
    if (!folder.isValid())
        return fail("Could not create a temporary test directory");

    using namespace flowd;
    constexpr auto uri = "http://127.0.0.1/data";
    DownloadOptions options{uri, {folder.filePath("test.bin"), DestinationKind::File}};
    auto invalid = options;
    invalid.source = "not a URI";
    auto target = prepareDownload(invalid);
    if (target || target.error().code != DownloadErrorCode::InvalidRequest)
        return fail("Expected InvalidRequest for a malformed URI");
    invalid.source = "https:///missing-host";
    target = prepareDownload(invalid);
    if (target || target.error().code != DownloadErrorCode::InvalidRequest)
        return fail("Expected InvalidRequest for an HTTP URL without a host");

    auto unsupported = options;
    unsupported.source = "magnet:?xt=urn:btih:test";
    const auto rejected = download(unsupported);
    if (rejected.status != DownloadStatus::Failed || !rejected.error || rejected.error->code != DownloadErrorCode::UnsupportedProtocol)
        return fail("Expected UnsupportedProtocol for an unimplemented URI scheme");

    const auto cancelled = download(options, [] { return true; });
    if (cancelled.status != DownloadStatus::Cancelled || !cancelled.error || cancelled.error->code != DownloadErrorCode::Cancelled ||
        QFile::exists(options.destination.path + ".flowd.part"))
        return fail("Expected early cancellation without creating a partial file");

    {
        QLockFile lock(options.destination.path + ".flowd.lock");
        if (!lock.tryLock())
            return fail("Could not reserve the output in the test");
        const auto busy = download(options);
        if (busy.status != DownloadStatus::Failed || !busy.error || busy.error->code != DownloadErrorCode::DestinationBusy)
            return fail("Expected DestinationBusy for a locked output");
    }

    {
        QFile existing(options.destination.path);
        if (!existing.open(QIODevice::WriteOnly))
            return fail("Could not create the existing output in the test");
        existing.close();
        const auto result = download(options);
        if (result.status != DownloadStatus::Failed || !result.error || result.error->code != DownloadErrorCode::DestinationExists)
            return fail("Expected DestinationExists without network access");
    }

    const QUrl requested(uri);
    const detail::HttpResourceInfo remote{requested, "\"v1\"", 2 * MiB};
    auto checkpoint = detail::HttpResumeCheckpoint::create(requested, remote, MiB);
    if (!checkpoint)
        return fail("Expected to create a checkpoint for a strong ETag");
    checkpoint->mark(0);
    if (auto result = checkpoint->save(folder.path()); result || result.error().code != DownloadErrorCode::CheckpointIo)
        return fail("Expected CheckpointIo for a checkpoint path that is a directory");
    const auto path = folder.filePath("state.json");
    if (!checkpoint->save(path))
        return fail("Expected to save a checkpoint to a file");
    const auto loaded = detail::HttpResumeCheckpoint::load(path, requested, remote);
    if (!loaded || !loaded->contains(0) || loaded->contains(1))
        return fail("Expected the original bitmap after reopening a checkpoint");
    const detail::HttpResourceInfo changed{requested, "\"v2\"", 2 * MiB};
    if (auto result = detail::HttpResumeCheckpoint::load(path, requested, changed);
        result || result.error().code != DownloadErrorCode::RemoteChanged)
        return fail("Expected RemoteChanged for a different ETag");
    if (auto result = detail::HttpResumeCheckpoint::load(folder.path(), requested, remote);
        result || result.error().code != DownloadErrorCode::InvalidCheckpoint)
        return fail("Expected InvalidCheckpoint for invalid checkpoint input");
    return 0;
}
