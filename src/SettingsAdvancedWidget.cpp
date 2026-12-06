#include "SettingsAdvancedWidget.h"
#include "ui_SettingsAdvancedWidget.h"

#include <QEvent>

SettingsAdvancedWidget::SettingsAdvancedWidget(QWidget* parent) : QWidget(parent), ui(new Ui::SettingsAdvancedWidget)
{
    ui->setupUi(this);
}

SettingsAdvancedWidget::~SettingsAdvancedWidget()
{
    delete ui;
}

void SettingsAdvancedWidget::changeEvent(QEvent* event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::LanguageChange)
        ui->retranslateUi(this);
}
