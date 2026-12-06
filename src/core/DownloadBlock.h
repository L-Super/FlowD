#pragma once

#include <QtTypes>

namespace flowd::detail {

// Half-open byte interval [offset, offset + length) in a download's output file.
struct DownloadBlock {
    qint64 offset;
    qint64 length;
};

} // namespace flowd::detail
