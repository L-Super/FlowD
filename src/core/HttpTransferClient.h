#pragma once

#include "core/DownloadBlock.h"
#include "core/DownloadService.h"
#include "core/HttpResourceInfo.h"

#include <QNetworkAccessManager>

namespace flowd::detail {

// One client per worker thread; its connection pool is reused across blocks.
class HttpTransferClient {
public:
    using BodyConsumer = std::function<DownloadExpected<void>(QByteArrayView)>;
    HttpTransferClient(const CancellationCheck& cancel, std::uint64_t logId, const HttpRequestHeaders& headers, const QUrl& source);
    [[nodiscard]] DownloadExpected<HttpResourceInfo> probeResource(const QUrl& url);
    [[nodiscard]] DownloadExpected<void> fetchRange(const HttpResourceInfo& remote, DownloadBlock block, const BodyConsumer& consume);
    [[nodiscard]] DownloadExpected<qint64> streamResource(const QUrl& url, const std::function<DownloadExpected<void>(qint64)>& headers,
                                         const BodyConsumer& consume);

private:
    enum class BodyAction { Read, Skip };
    enum class RequestKind { Transfer, RangeProbe };
    [[nodiscard]] DownloadExpected<void> performGet(const QUrl& url, const QByteArray& range, const QByteArray& etag,
                                     const std::function<DownloadExpected<BodyAction>(QNetworkReply&)>& headers,
                                     const BodyConsumer& consume, RequestKind kind = RequestKind::Transfer, int redirectsLeft = 10);

    const CancellationCheck& cancel_;
    const std::uint64_t logId_;
    const HttpRequestHeaders& requestHeaders_;
    const QUrl& source_;
    QNetworkAccessManager manager_;
};

bool isHttpUrl(const QUrl& url);

} // namespace flowd::detail
