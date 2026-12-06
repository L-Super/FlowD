#pragma once

#include <QByteArray>
#include <QUrl>

namespace flowd::detail {

// Effective HTTP resource identity used to validate all ranged responses and resume data.
struct HttpResourceInfo {
    QUrl url;
    QByteArray etag;
    qint64 size = -1;
};

} // namespace flowd::detail
