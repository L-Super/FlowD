#include "core/DownloadService.h"
#include "core/HttpDownloadBackend.h"
#include "core/DownloadErrorHelpers.h"

#include <algorithm>
#include <exception>
#include <ranges>
#include <string_view>
#include <utility>

namespace flowd {
namespace {

struct DownloadProtocolBackend {
    std::string_view scheme;
    DownloadExpected<PreparedDownload> (*prepare)(const DownloadOptions&);
    DownloadExpected<QStringList> (*run)(const DownloadOptions&, const DownloadDestination&, const CancellationCheck&, const ProgressCallback&);
};

constexpr DownloadProtocolBackend backends[] = {
    {"http", detail::prepareHttpDownload, detail::runHttpDownload},
    {"https", detail::prepareHttpDownload, detail::runHttpDownload},
};

bool letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

DownloadExpected<const DownloadProtocolBackend*> selectDownloadBackend(std::string_view source)
{
    const auto colon = source.find(':');
    const auto scheme = source.substr(0, colon);
    if (colon == std::string_view::npos || scheme.empty() || !letter(scheme.front()) ||
        !std::ranges::all_of(scheme, [](char c) { return letter(c) || (c >= '0' && c <= '9') ||
                                                       c == '+' || c == '-' || c == '.'; }))
        return detail::fail(DownloadErrorCode::InvalidRequest, "Provide a valid URI with a download scheme");

    for (const auto& backend : backends) {
        if (std::ranges::equal(scheme, backend.scheme, [](char a, char b) {
                return (a >= 'A' && a <= 'Z' ? a + ('a' - 'A') : a) == b;
            }))
            return &backend;
    }
    return detail::fail(DownloadErrorCode::UnsupportedProtocol,
                        "Unsupported download protocol: " + QString::fromLatin1(scheme.data(), scheme.size()));
}

DownloadResult failed(DownloadError error)
{
    const auto status = error.code == DownloadErrorCode::Cancelled ? DownloadStatus::Cancelled : DownloadStatus::Failed;
    return {status, {}, std::move(error)};
}

} // namespace

DownloadExpected<PreparedDownload> prepareDownload(const DownloadOptions& options)
{
    try {
        const auto backend = selectDownloadBackend(options.source);
        if (!backend)
            return std::unexpected(backend.error());
        return (*backend)->prepare(options);
    } catch (const std::exception& error) {
        return std::unexpected(detail::internalError(error));
    } catch (...) {
        return detail::fail(DownloadErrorCode::Internal, "Unknown preparation error");
    }
}

DownloadResult download(const DownloadOptions& options, const CancellationCheck& cancelled, const ProgressCallback& report)
{
    try {
        const auto backend = selectDownloadBackend(options.source);
        if (!backend)
            return failed(backend.error());
        const auto target = (*backend)->prepare(options);
        if (!target)
            return failed(target.error());
        auto files = (*backend)->run(options, target->destination, cancelled, report);
        return files ? DownloadResult{DownloadStatus::Completed, std::move(*files), std::nullopt}
                     : failed(std::move(files.error()));
    } catch (const std::exception& error) {
        return failed(detail::internalError(error));
    } catch (...) {
        return failed({DownloadErrorCode::Internal, "Unknown download error"});
    }
}

} // namespace flowd
