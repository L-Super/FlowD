#pragma once

#include "DownloadTaskRecord.h"

#include <QDialog>

QT_BEGIN_NAMESPACE
namespace Ui {
    class FileInformationWidget;
}
QT_END_NAMESPACE

class FileInformationWidget : public QDialog {
    Q_OBJECT

public:
    explicit FileInformationWidget(const DownloadTaskRecord& task, QWidget* parent = nullptr);
    ~FileInformationWidget() override;

protected:
    void changeEvent(QEvent* event) override;

private:
    void refreshStatus();

    Ui::FileInformationWidget* ui;
    DownloadTaskRecord task_;
};
