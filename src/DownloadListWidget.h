#pragma once

#include "DownloadTaskRecord.h"

#include <QHash>
#include <QWidget>

namespace Ui { class DownloadListWidget; }
class QListWidget;
class QListWidgetItem;
class DownloadItemWidget;

class DownloadListWidget : public QWidget {
    Q_OBJECT
public:
    explicit DownloadListWidget(QWidget* parent = nullptr);
    ~DownloadListWidget() override;
    void updateTask(const DownloadTaskRecord& task);
    void updateProgress(const DownloadTaskRecord& task, double speed);
    void removeTask(const QString& id);

signals:
    void newDownloadRequested();
    void toggleRequested(const QString& id);
    void removeRequested(const QString& id, bool deleteFiles);

protected:
    void changeEvent(QEvent* event) override;

private:
    void refreshEmptyStates();

    struct Row {
        QListWidget* list;
        QListWidgetItem* item;
        DownloadItemWidget* widget;
    };
    Ui::DownloadListWidget* ui;
    QHash<QString, Row> rows_;
};
