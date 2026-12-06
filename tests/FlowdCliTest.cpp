#include <gtest/gtest.h>

#include <QCoreApplication>
#include <QFile>
#include <QDir>
#include <QFileInfo>
#include <QList>
#include <QProcess>
#include <QTemporaryDir>
#include <QTcpServer>
#include <QTcpSocket>

#include <memory>

namespace {

struct ProcessResult {
    bool started = false;
    bool finished = false;
    int exitCode = -1;
    QByteArray standardOutput;
    QByteArray standardError;
    QString error;
};

QString cliPath()
{
    return qEnvironmentVariable("FLOWD_CLI_PATH");
}

ProcessResult runCli(const QStringList& arguments, int timeoutMs = 15'000)
{
    ProcessResult result;
    QProcess process;
    process.setProgram(cliPath());
    process.setArguments(arguments);
    process.start();
    result.started = process.waitForStarted(5'000);
    if (!result.started) {
        result.error = process.errorString();
        return result;
    }
    result.finished = process.waitForFinished(timeoutMs);
    if (!result.finished) {
        process.kill();
        process.waitForFinished(5'000);
        result.error = "CLI did not finish within the test timeout";
    }
    result.exitCode = process.exitCode();
    result.standardOutput = process.readAllStandardOutput();
    result.standardError = process.readAllStandardError();
    if (result.error.isEmpty() && process.error() != QProcess::UnknownError)
        result.error = process.errorString();
    return result;
}

bool serveHttp(QTcpServer& server, const QByteArray& body, int requestCount, QString* error)
{
    const QByteArray response = "HTTP/1.1 200 OK\r\n"
                                "Content-Type: application/octet-stream\r\n"
                                "Content-Length: " + QByteArray::number(body.size()) + "\r\n"
                                "Connection: close\r\n\r\n" + body;
    for (int i = 0; i < requestCount; ++i) {
        if (!server.waitForNewConnection(5'000)) {
            if (error)
                *error = QString{"Timed out waiting for HTTP request %1: %2"}.arg(i + 1).arg(server.errorString());
            return false;
        }
        std::unique_ptr<QTcpSocket> socket(server.nextPendingConnection());
        if (!socket) {
            if (error)
                *error = "HTTP server returned no pending socket";
            return false;
        }
        QByteArray request;
        while (!request.contains("\r\n\r\n")) {
            if (!socket->waitForReadyRead(5'000)) {
                if (error)
                    *error = "Timed out reading HTTP request";
                return false;
            }
            request += socket->readAll();
        }
        socket->write(response);
        socket->waitForBytesWritten(5'000);
        socket->disconnectFromHost();
        socket->waitForDisconnected(5'000);
    }
    return true;
}

class FlowdCliTest : public ::testing::Test {
protected:
    void SetUp() override
    {
        ASSERT_FALSE(cliPath().isEmpty()) << "FLOWD_CLI_PATH is not set";
        ASSERT_TRUE(folder_.isValid());
        output_ = folder_.filePath("result.bin");
    }

    QString output_;
    QTemporaryDir folder_;
};

TEST_F(FlowdCliTest, InvalidArgumentsReturnUsageError)
{
    const auto result = runCli({"--quiet"});
    ASSERT_TRUE(result.started) << result.error.toStdString();
    ASSERT_TRUE(result.finished) << result.error.toStdString();
    EXPECT_EQ(result.exitCode, 2);
    EXPECT_TRUE(result.standardError.contains("Invalid arguments"));
}

TEST_F(FlowdCliTest, HelpAndVersionOptionsReturnSuccess)
{
    const auto help = runCli({"--help"});
    ASSERT_TRUE(help.started) << help.error.toStdString();
    ASSERT_TRUE(help.finished) << help.error.toStdString();
    EXPECT_EQ(help.exitCode, 0);
    EXPECT_TRUE(help.standardOutput.contains("Usage:"));

    const auto version = runCli({"--version"});
    ASSERT_TRUE(version.started) << version.error.toStdString();
    ASSERT_TRUE(version.finished) << version.error.toStdString();
    EXPECT_EQ(version.exitCode, 0);
    EXPECT_TRUE(version.standardOutput.contains("1.0.0.0"));
}

TEST_F(FlowdCliTest, InvalidOptionValuesReturnUsageError)
{
    const QList<QStringList> invalidArguments = {
        {"--quiet", "--threads", "0", "http://127.0.0.1:1/file"},
        {"--quiet", "--threads", "-1", "http://127.0.0.1:1/file"},
        {"--quiet", "--block-size", "0", "http://127.0.0.1:1/file"},
        {"--quiet", "--block-size", "257", "http://127.0.0.1:1/file"},
        {"--quiet", "--writer", "unknown", "http://127.0.0.1:1/file"},
    };

    for (const auto& arguments : invalidArguments) {
        const auto result = runCli(arguments);
        ASSERT_TRUE(result.started) << result.error.toStdString();
        ASSERT_TRUE(result.finished) << result.error.toStdString();
        EXPECT_EQ(result.exitCode, 2) << arguments.join(' ').toStdString();
        EXPECT_TRUE(result.standardError.contains("Invalid arguments")) << arguments.join(' ').toStdString();
    }
}

TEST_F(FlowdCliTest, UnsupportedProtocolDoesNotCreateOutput)
{
    const auto result = runCli({"--quiet", "-o", output_,
                                "magnet:?xt=urn:btih:test"});
    ASSERT_TRUE(result.started) << result.error.toStdString();
    ASSERT_TRUE(result.finished) << result.error.toStdString();
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_TRUE(result.standardError.contains("Unsupported download protocol"));
    EXPECT_FALSE(QFileInfo::exists(output_));
    EXPECT_FALSE(QFileInfo::exists(output_ + ".flowd.part"));
    EXPECT_FALSE(QFileInfo::exists(output_ + ".flowd.json"));
}

TEST_F(FlowdCliTest, DownloadsFileAndPrintsOutputPath)
{
    QTcpServer server;
    ASSERT_TRUE(server.listen(QHostAddress::LocalHost, 0)) << server.errorString().toStdString();
    const auto body = QByteArrayLiteral("FlowD CLI GoogleTest payload\n");
    const auto url = QString{"http://127.0.0.1:%1/file.bin"}.arg(server.serverPort());

    QProcess process;
    process.setProgram(cliPath());
    process.setArguments({"--quiet", "--writer", "positional",
                          "--threads", "64", "-o", output_, url});
    process.start();
    ASSERT_TRUE(process.waitForStarted(5'000)) << process.errorString().toStdString();

    QString serverError;
    ASSERT_TRUE(serveHttp(server, body, 2, &serverError)) << serverError.toStdString();
    ASSERT_TRUE(process.waitForFinished(15'000)) << process.errorString().toStdString();

    EXPECT_EQ(process.exitCode(), 0);
    const auto printedPath = QString::fromUtf8(process.readAllStandardOutput()).trimmed();
    EXPECT_EQ(QDir::cleanPath(printedPath), QDir::cleanPath(QFileInfo(output_).absoluteFilePath()));
    EXPECT_TRUE(process.readAllStandardError().isEmpty());

    QFile output(output_);
    ASSERT_TRUE(output.open(QIODevice::ReadOnly)) << output.errorString().toStdString();
    EXPECT_EQ(output.readAll(), body);
    EXPECT_FALSE(QFileInfo::exists(output_ + ".flowd.part"));
    EXPECT_FALSE(QFileInfo::exists(output_ + ".flowd.json"));
}

TEST_F(FlowdCliTest, ExistingOutputIsNeverOverwritten)
{
    QFile output(output_);
    ASSERT_TRUE(output.open(QIODevice::WriteOnly));
    ASSERT_EQ(output.write("original"), 8);
    output.close();

    const auto result = runCli({"--quiet", "-o", output_,
                                "http://127.0.0.1:1/should-not-be-requested"});
    ASSERT_TRUE(result.started) << result.error.toStdString();
    ASSERT_TRUE(result.finished) << result.error.toStdString();
    EXPECT_EQ(result.exitCode, 1);
    EXPECT_TRUE(result.standardError.contains("already exists"));

    ASSERT_TRUE(output.open(QIODevice::ReadOnly));
    EXPECT_EQ(output.readAll(), QByteArrayLiteral("original"));
}

} // namespace

int main(int argc, char** argv)
{
    QCoreApplication application(argc, argv);
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
