#include "DownloadHistoryStore.h"

#include <QCoreApplication>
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
    const auto path = folder.filePath("history.db");

    DownloadTaskRecord task;
    task.id = "test-download";
    task.protocol = "http";
    task.source = "https://example.com/file.bin";
    task.destination = folder.filePath("file.bin");
    task.state = DownloadTaskState::Running;
    task.total = 4096;
    task.checkpointed = 1024;

    {
        DownloadHistoryStore history(path);
        if (!history.error().isEmpty() || !history.load().empty() || !history.store(task))
            return fail("Could not initialize or write the new history database");
    }
    {
        DownloadHistoryStore history(path);
        const auto tasks = history.load();
        if (tasks.size() != 1 || tasks.front().id != task.id || tasks.front().source != task.source ||
            tasks.front().state != DownloadTaskState::Paused || tasks.front().received != task.checkpointed)
            return fail("Could not restore the interrupted task from history");
        task.state = DownloadTaskState::Completed;
        task.files = {task.destination};
        if (!history.store(task))
            return fail("Could not update the saved task");
    }
    {
        DownloadHistoryStore history(path);
        const auto tasks = history.load();
        if (tasks.size() != 1 || tasks.front().state != DownloadTaskState::Completed ||
            tasks.front().received != task.total || tasks.front().files != task.files || !history.remove(task.id))
            return fail("Could not read or remove the completed task");
    }
    DownloadHistoryStore history(path);
    if (!history.load().empty() || !history.error().isEmpty())
        return fail("Deleted task reappeared after reopening the database");
    return 0;
}
