#pragma once

#include "core/DownloadService.h"

#include <QString>
#include <QStringList>

enum class DownloadTaskState { Running, Pausing, Paused, Failed, Completed };

struct DownloadTaskRecord {
    QString id;
    QString protocol;
    QString source;
    QString destination;
    flowd::DestinationKind destinationKind = flowd::DestinationKind::File;
    int workers = 8;
    DownloadTaskState state = DownloadTaskState::Paused;
    qint64 received = 0;
    qint64 total = -1;
    qint64 checkpointed = 0;
    QString error;
    QStringList files;
};
