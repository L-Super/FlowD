#include "SettingsWidget.h"
#include "ui_SettingsWidget.h"

#include "SettingsAdvancedWidget.h"
#include "SettingsBasicWidget.h"

#include <QEvent>
#include <QScrollBar>

SettingsWidget::SettingsWidget(QWidget* parent)
    : QWidget(parent), ui(new Ui::SettingsWidget), basicWidget(new SettingsBasicWidget(this)),
      advancedWidget(new SettingsAdvancedWidget(this))
{
    ui->setupUi(this);

    ui->settingsScroll->setWidget(basicWidget);
    ui->advancedSettingsScroll->setWidget(advancedWidget);
    ui->stackedWidget->setCurrentIndex(0);

    ui->basicTabButton->setChecked(true);

    connect(ui->basicTabButton, &QPushButton::clicked, this, [this] {
        ui->stackedWidget->setCurrentIndex(0);
        ui->basicTabButton->setChecked(true);
        ui->settingsScroll->verticalScrollBar()->setValue(0);
        ui->advanceTabButton->setChecked(false);
    });
    connect(ui->advanceTabButton, &QPushButton::clicked, this, [this] {
        ui->stackedWidget->setCurrentIndex(1);
        ui->advancedSettingsScroll->verticalScrollBar()->setValue(0);
        ui->basicTabButton->setChecked(false);
        ui->advanceTabButton->setChecked(true);
    });
}

SettingsWidget::~SettingsWidget()
{
    delete ui;
}

void SettingsWidget::changeEvent(QEvent* event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::LanguageChange)
        ui->retranslateUi(this);
}
