#pragma once

#include "core/DownloadService.h"

#include <exception>
#include <utility>

namespace flowd::detail {

inline std::unexpected<DownloadError> fail(DownloadErrorCode code, QString message)
{
    return std::unexpected(DownloadError{code, std::move(message)});
}

inline std::unexpected<DownloadError> cancelledDownload()
{
    return fail(DownloadErrorCode::Cancelled, "Download cancelled");
}

inline DownloadError internalError(const std::exception& error)
{
    return {DownloadErrorCode::Internal, QString::fromUtf8(error.what())};
}

} // namespace flowd::detail
