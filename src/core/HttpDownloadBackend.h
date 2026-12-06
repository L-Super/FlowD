#pragma once

#include "core/DownloadService.h"

namespace flowd::detail {
[[nodiscard]] DownloadExpected<PreparedDownload> prepareHttpDownload(const DownloadOptions& options);
[[nodiscard]] DownloadExpected<QStringList> runHttpDownload(const DownloadOptions& options, const DownloadDestination& destination,
                                                   const CancellationCheck& cancelled, const ProgressCallback& report);
} // namespace flowd::detail
