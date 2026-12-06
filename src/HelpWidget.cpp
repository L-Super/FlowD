#include "HelpWidget.h"
#include "ui_HelpWidget.h"
#include "utils/AppPaths.h"

#include <QDesktopServices>
#include <QEvent>
#include <QMessageBox>
#include <QUrl>

HelpWidget::HelpWidget(QWidget* parent) : QWidget(parent), ui(new Ui::HelpWidget)
{
    ui->setupUi(this);
    connect(ui->openLogFolderButton, &QPushButton::clicked, this, [this] {
        if (!QDesktopServices::openUrl(QUrl::fromLocalFile(utils::AppPaths::instance().logDirectory())))
            QMessageBox::warning(this, tr("Download Logs"), tr("Could not open the log folder."));
    });
}

HelpWidget::~HelpWidget()
{
    delete ui;
}

void HelpWidget::changeEvent(QEvent* event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::LanguageChange)
        ui->retranslateUi(this);
}
