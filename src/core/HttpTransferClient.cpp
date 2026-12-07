#include "core/HttpTransferClient.h"
#include "core/DownloadErrorHelpers.h"

#include <QElapsedTimer>
#include <QEventLoop>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QTimer>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <limits>

namespace flowd::detail {
namespace {

int status(const QNetworkReply& reply)
{
    return reply.attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
}

qint64 number(const QString& text)
{
    if (text.isEmpty() || std::any_of(text.begin(), text.end(), [](QChar c) { return c < u'0' || c > u'9'; }))
        return -1;
    bool ok = false;
    const auto value = text.toLongLong(&ok);
    return ok ? value : -1;
}

DownloadExpected<qint64> length(const QNetworkReply& reply)
{
    if (!reply.hasRawHeader("Content-Length"))
        return -1;
    const auto result = number(QString::fromLatin1(reply.rawHeader("Content-Length").trimmed()));
    if (result < 0)
        return fail(DownloadErrorCode::InvalidResponse, "Invalid Content-Length");
    return result;
}

QByteArray strongTag(const QNetworkReply& reply)
{
    const auto etag = reply.rawHeader("ETag").trimmed();
    if (etag.size() < 2 || etag.front() != '"' || etag.back() != '"')
        return {};
    for (qsizetype i = 1; i < etag.size() - 1; ++i) {
        const auto c = static_cast<unsigned char>(etag[i]);
        if (c < 0x21 || c == 0x22 || c == 0x7f)
            return {};
    }
    return etag;
}

DownloadExpected<void> requireIdentity(const QNetworkReply& reply)
{
    const auto encoding = reply.rawHeader("Content-Encoding").trimmed().toLower();
    if (!encoding.isEmpty() && encoding != "identity")
        return fail(DownloadErrorCode::InvalidResponse, "Server sent an unsupported Content-Encoding");
    return {};
}

struct ByteRange { qint64 first; qint64 last; qint64 total; };

DownloadExpected<ByteRange> contentRange(const QNetworkReply& reply)
{
    static const QRegularExpression pattern(R"(\Abytes ([0-9]+)-([0-9]+)/([0-9]+)\z)",
                                            QRegularExpression::CaseInsensitiveOption);
    const auto match = pattern.match(QString::fromLatin1(reply.rawHeader("Content-Range").trimmed()));
    const ByteRange range{number(match.captured(1)), number(match.captured(2)), number(match.captured(3))};
    if (range.first < 0 || range.last < range.first || range.total <= range.last)
        return fail(DownloadErrorCode::InvalidResponse, "Invalid Content-Range in HTTP 206 response");
    const auto size = length(reply);
    if (!size)
        return std::unexpected(size.error());
    if (*size >= 0 && *size != range.last - range.first + 1)
        return fail(DownloadErrorCode::InvalidResponse, "Content-Length disagrees with Content-Range");
    return range;
}

std::unexpected<DownloadError> unexpectedStatus(const QNetworkReply& reply)
{
    return fail(DownloadErrorCode::InvalidResponse, QString{"Unexpected HTTP status %1: %2"}.arg(status(reply)).arg(reply.errorString()));
}

} // namespace

bool isHttpUrl(const QUrl& url)
{
    return url.isValid() && !url.host().isEmpty() &&
           (url.scheme() == "http" || url.scheme() == "https");
}

HttpTransferClient::HttpTransferClient(const CancellationCheck& cancel, std::uint64_t logId,
                                       const HttpRequestHeaders& headers, const QUrl& source)
    : cancel_(cancel), logId_(logId), requestHeaders_(headers), source_(source) {}

DownloadExpected<void> HttpTransferClient::performGet(const QUrl& url, const QByteArray& range, const QByteArray& etag,
                        const std::function<DownloadExpected<BodyAction>(QNetworkReply&)>& headers,
                        const BodyConsumer& consume, RequestKind kind, int redirectsLeft)
{
    if (cancel_ && cancel_())
        return cancelledDownload();
    QNetworkRequest request(url);
    const bool hasPrivateHeaders = !requestHeaders_.cookie.isEmpty() || !requestHeaders_.referer.isEmpty();
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, hasPrivateHeaders
        ? QNetworkRequest::ManualRedirectPolicy : QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    request.setMaximumRedirectsAllowed(10);
    constexpr int transferTimeoutMs = 30'000;
    request.setTransferTimeout(transferTimeoutMs);
    request.setRawHeader("Accept-Encoding", "identity");
    if (!requestHeaders_.userAgent.isEmpty())
        request.setRawHeader("User-Agent", requestHeaders_.userAgent);
    if (!requestHeaders_.cookie.isEmpty())
        request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    if (hasPrivateHeaders && url.scheme() == source_.scheme() && url.host() == source_.host()) {
        const int defaultPort = url.scheme() == "https" ? 443 : 80;
        if (url.port(defaultPort) == source_.port(defaultPort)) {
            if (!requestHeaders_.referer.isEmpty())
                request.setRawHeader("Referer", requestHeaders_.referer);
            if (!requestHeaders_.cookie.isEmpty())
                request.setRawHeader("Cookie", requestHeaders_.cookie);
        }
    }
    if (!range.isEmpty())
        request.setRawHeader("Range", range);
    if (!etag.isEmpty())
        request.setRawHeader("If-Range", etag);

    std::unique_ptr<QNetworkReply> reply(manager_.get(request));
    reply->setReadBufferSize(512 * 1024);
    QEventLoop loop;
    std::optional<DownloadError> failure;
    bool checked = false;
    bool skipped = false;
    bool done = false;
    qint64 bodyBytes = 0;
    QElapsedTimer lastBody;
    lastBody.start();
    QByteArray buffer(128 * 1024, Qt::Uninitialized);
    QUrl redirect;
    auto abortWith = [&](DownloadError error) {
        failure = std::move(error);
        reply->abort();
    };
    auto receive = [&]() -> DownloadExpected<void> {
        if (!checked) {
            const int code = status(*reply);
            if (hasPrivateHeaders) {
                const auto target = reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl();
                if (!target.isEmpty()) {
                    redirect = url.resolved(target);
                    skipped = true;
                    reply->abort();
                    return {};
                }
            }
            if (code == 0 || (code >= 300 && code < 400 && !reply->isFinished()))
                return {};
            if (!isHttpUrl(reply->url()))
                return fail(DownloadErrorCode::InvalidResponse, "Redirect target is not HTTP(S)");
            const auto BodyAction = headers(*reply);
            if (!BodyAction)
                return std::unexpected(BodyAction.error());
            checked = true;
            if (*BodyAction == BodyAction::Skip) {
                skipped = true;
                reply->abort();
                return {};
            }
        }
        while (reply->bytesAvailable() > 0) {
            if (cancel_ && cancel_())
                return cancelledDownload();
            const auto size = reply->read(buffer.data(), static_cast<qint64>(buffer.size()));
            if (size <= 0)
                break;
            bodyBytes += size;
            lastBody.restart();
            if (auto consumed = consume(QByteArrayView(buffer.data(), static_cast<qsizetype>(size))); !consumed)
                return consumed;
        }
        return {};
    };
    auto drain = [&] {
        if (failure || skipped)
            return;
        try {
            if (auto result = receive(); !result)
                abortWith(std::move(result.error()));
        } catch (const std::exception& error) {
            // Never let an exception from a library or user callback cross Qt's event dispatch.
            abortWith(internalError(error));
        } catch (...) {
            abortWith({DownloadErrorCode::Internal, "Unknown error in HTTP callback"});
        }
    };
    QObject::connect(reply.get(), &QNetworkReply::metaDataChanged, &loop, drain);
    QObject::connect(reply.get(), &QNetworkReply::readyRead, &loop, drain);
    QObject::connect(reply.get(), &QNetworkReply::finished, &loop, [&] {
        drain();
        done = true;
        loop.quit();
    });
    QTimer ticker;
    QObject::connect(&ticker, &QTimer::timeout, &loop, [&] {
        if (!failure && !skipped && cancel_ && cancel_())
            abortWith({DownloadErrorCode::Cancelled, "Download cancelled"});
    });
    ticker.start(75);
    if (reply->isFinished())
        drain();
    else if (!done)
        loop.exec();
    if (failure)
        return std::unexpected(std::move(*failure));
    if (!redirect.isEmpty()) {
        if (redirectsLeft == 0 || !isHttpUrl(redirect) ||
            (url.scheme() == "https" && redirect.scheme() != "https"))
            return fail(DownloadErrorCode::InvalidResponse, "Invalid, insecure, or excessive HTTP redirects");
        ticker.stop();
        reply.reset();
        return performGet(redirect, range, etag, headers, consume, kind, redirectsLeft - 1);
    }
    // If a server closes without answering the Range probe, allow one normal GET.
    // Never swallow disconnects after a response or during a payload transfer.
    if (kind == RequestKind::RangeProbe && !checked && status(*reply) == 0 &&
        reply->error() == QNetworkReply::RemoteHostClosedError) {
        if (logId_)
            spdlog::debug("download [{}] range probe closed before response; trying full GET", logId_);
        return {};
    }
    if (!skipped && (!checked || reply->error() != QNetworkReply::NoError)) {
        const bool timedOut = reply->error() == QNetworkReply::TimeoutError;
        const auto expected = length(*reply).value_or(-1);
        if (logId_) {
            // Only log client-generated ranges and parsed numeric metadata, not errorString(),
            // raw response headers or URLs (including those reached by redirects).
            const auto* phase = kind == RequestKind::RangeProbe ? "probe" : range.isEmpty() ? "stream" : "range";
            spdlog::warn("download [{}] HTTP {} {}: status={} http2={} range={} body_bytes={} "
                         "content_length={} since_last_body_ms={} timeout_ms={} qt_error={}",
                         logId_, phase, timedOut ? "timed out" : "failed", status(*reply),
                         reply->attribute(QNetworkRequest::Http2WasUsedAttribute).toBool(), range.constData(),
                         bodyBytes, expected, lastBody.elapsed(), transferTimeoutMs, static_cast<int>(reply->error()));
        }
        if (timedOut && expected >= 0)
            return fail(DownloadErrorCode::Timeout,
                        QString{"HTTP transfer timed out after receiving %1 of %2 bytes in the response"}
                            .arg(bodyBytes).arg(expected));
        return fail(timedOut ? DownloadErrorCode::Timeout : DownloadErrorCode::Network, reply->errorString());
    }
    return {};
}

DownloadExpected<HttpResourceInfo> HttpTransferClient::probeResource(const QUrl& url)
{
    HttpResourceInfo result{url, {}, -1};
    qint64 received = 0;
    bool partial = false;
    auto request = performGet(url, "bytes=0-0", {}, [&](QNetworkReply& reply) -> DownloadExpected<BodyAction> {
        result.url = reply.url();
        if (status(reply) == 200)
            return BodyAction::Skip; // Do not transfer the entire response just to detect Range.
        if (status(reply) == 416 && reply.rawHeader("Content-Range").trimmed().toLower() == "bytes */0")
            return BodyAction::Skip; // Confirm empty via an ordinary GET.
        if (status(reply) != 206)
            return unexpectedStatus(reply);
        if (auto encoding = requireIdentity(reply); !encoding)
            return std::unexpected(encoding.error());
        const auto range = contentRange(reply);
        if (!range)
            return std::unexpected(range.error());
        if (range->first != 0 || range->last != 0)
            return fail(DownloadErrorCode::InvalidResponse, "Server returned the wrong probe range");
        result.etag = strongTag(reply);
        result.size = range->total;
        partial = true;
        return BodyAction::Read;
    }, [&](QByteArrayView bytes) -> DownloadExpected<void> {
        received += bytes.size();
        if (received > 1)
            return fail(DownloadErrorCode::InvalidResponse, "Range probe returned excess data");
        return {};
    }, RequestKind::RangeProbe);
    if (!request)
        return std::unexpected(std::move(request.error()));
    if (partial && received != 1)
        return fail(DownloadErrorCode::InvalidResponse, "Incomplete range probe");
    return result;
}

DownloadExpected<void> HttpTransferClient::fetchRange(const HttpResourceInfo& remote, DownloadBlock block, const BodyConsumer& consume)
{
    const auto last = block.offset + block.length - 1;
    const auto range = "bytes=" + QByteArray::number(block.offset) + '-' + QByteArray::number(last);
    qint64 received = 0;
    auto request = performGet(remote.url, range, remote.etag, [&](QNetworkReply& reply) -> DownloadExpected<BodyAction> {
        if (status(reply) == 200 || status(reply) == 416)
            return fail(DownloadErrorCode::RemoteChanged, "Server rejected the range or the remote file changed");
        if (status(reply) != 206)
            return unexpectedStatus(reply);
        if (auto encoding = requireIdentity(reply); !encoding)
            return std::unexpected(encoding.error());
        const auto actual = contentRange(reply);
        if (!actual)
            return std::unexpected(actual.error());
        if (reply.url() != remote.url || actual->total != remote.size || strongTag(reply) != remote.etag)
            return fail(DownloadErrorCode::RemoteChanged, "Ranged response does not match the selected file and block");
        if (actual->first != block.offset || actual->last != last)
            return fail(DownloadErrorCode::InvalidResponse, "Ranged response does not match the selected file and block");
        return BodyAction::Read;
    }, [&](QByteArrayView bytes) -> DownloadExpected<void> {
        if (bytes.size() > block.length - received)
            return fail(DownloadErrorCode::InvalidResponse, "Range response exceeded its block");
        if (auto consumed = consume(bytes); !consumed)
            return consumed;
        received += bytes.size();
        return {};
    });
    if (!request)
        return request;
    if (received != block.length)
        return fail(DownloadErrorCode::InvalidResponse, "Incomplete range response");
    return {};
}

DownloadExpected<qint64> HttpTransferClient::streamResource(const QUrl& url, const std::function<DownloadExpected<void>(qint64)>& headers,
                             const BodyConsumer& consume)
{
    qint64 total = -1;
    qint64 received = 0;
    auto request = performGet(url, {}, {}, [&](QNetworkReply& reply) -> DownloadExpected<BodyAction> {
        if (status(reply) != 200 || reply.hasRawHeader("Content-Range"))
            return unexpectedStatus(reply);
        if (auto encoding = requireIdentity(reply); !encoding)
            return std::unexpected(encoding.error());
        const auto size = length(reply);
        if (!size)
            return std::unexpected(size.error());
        total = *size;
        if (auto accepted = headers(total); !accepted)
            return std::unexpected(std::move(accepted.error()));
        return BodyAction::Read;
    }, [&](QByteArrayView bytes) -> DownloadExpected<void> {
        if (bytes.size() > (total >= 0 ? total : std::numeric_limits<qint64>::max()) - received)
            return fail(DownloadErrorCode::InvalidResponse, "Response exceeded Content-Length");
        if (auto consumed = consume(bytes); !consumed)
            return consumed;
        received += bytes.size();
        return {};
    });
    if (!request)
        return std::unexpected(std::move(request.error()));
    if (total >= 0 && received != total)
        return fail(DownloadErrorCode::InvalidResponse, "Response ended before Content-Length");
    return received;
}

} // namespace flowd::detail
