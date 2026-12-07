#pragma once

#include "core/DownloadService.h"

#include <QDialog>

QT_BEGIN_NAMESPACE
namespace Ui {
    class NewDownloadDialog;
}
QT_END_NAMESPACE

class NewDownloadDialog : public QDialog {
    Q_OBJECT

public:
    explicit NewDownloadDialog(QWidget* parent = nullptr);
    ~NewDownloadDialog() override;

    QString downloadUrl();
    QString saveFilePath();
    QString fileName() const;
    unsigned int threadCount();
    flowd::HttpRequestHeaders requestHeaders() const;

protected:
    void changeEvent(QEvent* event) override;

protected slots:
    void showAdvanceOption(bool expanded);

private:
    Ui::NewDownloadDialog* ui;

};
