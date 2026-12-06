#pragma once

#include "DownloadTaskRecord.h"

#include <QWidget>

namespace Ui { class DownloadItemWidget; }

class DownloadItemWidget : public QWidget {
    Q_OBJECT
public:
    explicit DownloadItemWidget(const DownloadTaskRecord& task, QWidget* parent = nullptr);
    ~DownloadItemWidget() override;
    void setTask(const DownloadTaskRecord& task, double speed = 0);

protected:
    void changeEvent(QEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

signals:
    void toggleRequested(const QString& id);
    void removeRequested(const QString& id, bool deleteFiles);

private:
    void updateFileName();
    void refreshTaskDisplay();
    void updateProgressDisplay(const DownloadTaskRecord& task);
    void openFile();
    void confirmRemoval();
    void showDetails();
    Ui::DownloadItemWidget* ui;
    DownloadTaskRecord task_;
    double speed_ = 0;
    QString fileName_;
};
