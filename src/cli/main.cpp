#include "core/DownloadService.h"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QTextStream>

#include <atomic>
#include <csignal>
#include <optional>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {
static_assert(std::atomic<bool>::is_always_lock_free);
std::atomic<bool> interrupted = false;
#ifdef Q_OS_WIN
BOOL WINAPI interrupt(DWORD event)
{
    if (event != CTRL_C_EVENT && event != CTRL_BREAK_EVENT)
        return FALSE;
    interrupted.store(true, std::memory_order_relaxed);
    return TRUE;
}
#else
void interrupt(int) { interrupted.store(true, std::memory_order_relaxed); }
#endif

QString formatSpeed(const std::optional<double>& bytesPerSecond)
{
    constexpr auto kib = 1024;
    if (!bytesPerSecond)
        return "--";
    if (*bytesPerSecond >= flowd::MiB)
        return QString::number(*bytesPerSecond / flowd::MiB, 'f', 2) + " MiB/s";
    if (*bytesPerSecond >= kib)
        return QString::number(*bytesPerSecond / kib, 'f', 2) + " KiB/s";
    return QString::number(*bytesPerSecond, 'f', 2) + " B/s";
}

QString progressLine(const flowd::DownloadProgress& progress)
{
    const auto mib = [](qint64 bytes) { return QString::number(double(bytes) / flowd::MiB, 'f', 1); };
    QString line = mib(progress.received) + " MiB";
    if (progress.total >= 0)
        line += " / " + mib(progress.total) + " MiB";
    line += "  speed " + formatSpeed(progress.bytesPerSecond);
    if (progress.resumable)
        line += "  [checkpoint " + mib(progress.checkpointed) + " MiB]";
    return line;
}
} // namespace

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName("flowd-cli");
    QCoreApplication::setApplicationVersion(FLOWD_VERSION);
    QCommandLineParser parser;
    parser.setApplicationDescription("FlowD: parallel HTTP(S) downloads with safe checkpoints.");
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument("url", "Download URI (currently HTTP and HTTPS).");
    const QCommandLineOption output({"o", "output"}, "Destination file; an existing file is never overwritten.",
                                    "path");
    const QCommandLineOption threads({"j", "threads"}, "Parallel workers (at least 1).", "count", "8");
    const QCommandLineOption block("block-size", "Override automatic block size (1–256 MiB).", "MiB");
    const QCommandLineOption writer("writer", "Write backend: mmap or positional.", "mode", "mmap");
    const QCommandLineOption restart("restart", "Discard this output's partial state.");
    const QCommandLineOption quiet({"q", "quiet"}, "Hide progress.");
    parser.addOptions({output, threads, block, writer, restart, quiet});
    parser.process(app);
    QTextStream err(stderr);
    bool validThreads = false;
    bool validBlock = false;
    const int count = parser.value(threads).toInt(&validThreads);
    const bool explicitBlock = parser.isSet(block);
    const int mib = explicitBlock ? parser.value(block).toInt(&validBlock) : 0;
    const auto mode = parser.value(writer);
    if (parser.positionalArguments().size() != 1 || !validThreads || count < 1 ||
        (explicitBlock && (!validBlock || mib < 1 || mib > 256)) || (mode != u"mmap" && mode != u"positional")) {
        err << "Invalid arguments; run flowd-cli --help.\n";
        return 2;
    }
    const flowd::DownloadOptions options{parser.positionalArguments().front().toStdString(),
                                 {parser.value(output), parser.isSet(output)
                                     ? flowd::DestinationKind::File : flowd::DestinationKind::Automatic},
                                 count, parser.isSet(restart),
                                 {explicitBlock ? std::optional{mib * flowd::MiB} : std::nullopt,
                                  mode == u"mmap" ? flowd::FileWriteMode::Mapped : flowd::FileWriteMode::Positional}};
#ifdef Q_OS_WIN
    SetConsoleCtrlHandler(interrupt, TRUE);
#else
    std::signal(SIGINT, interrupt);
    std::signal(SIGTERM, interrupt);
#endif
    const flowd::ProgressCallback onProgress = parser.isSet(quiet) ? flowd::ProgressCallback{} : flowd::ProgressCallback([&](const flowd::DownloadProgress& p) {
        err << progressLine(p) << Qt::endl;
    });
    const auto result = flowd::download(options, [] { return interrupted.load(std::memory_order_relaxed); }, onProgress);
    if (result.status != flowd::DownloadStatus::Completed) {
        err << "flowd: " << result.error->message << Qt::endl;
        return result.status == flowd::DownloadStatus::Cancelled ? 130 : 1;
    }
    QTextStream out(stdout);
    for (const auto& file : result.files)
        out << file << Qt::endl;
    return 0;
}
