#pragma once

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
    unsigned int threadCount();

protected:
    void changeEvent(QEvent* event) override;

protected slots:
    void showAdvanceOption(bool expanded);

private:
    Ui::NewDownloadDialog* ui;

};
