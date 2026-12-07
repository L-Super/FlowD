#include "SettingsAdvancedWidget.h"
#include "ui_SettingsAdvancedWidget.h"

#include "AppConfig.h"

#include <QEvent>

SettingsAdvancedWidget::SettingsAdvancedWidget(QWidget* parent) : QWidget(parent), ui(new Ui::SettingsAdvancedWidget)
{
    ui->setupUi(this);
    auto& config = AppConfig::instance();
    ui->userAgentLineEdit->setText(
        QString::fromStdString(config.getAdvance<std::string>("user_agent").value_or("")));
    connect(ui->userAgentLineEdit, &QLineEdit::textEdited, this, [](const QString& value) {
        AppConfig::instance().setAdvance("user_agent", value.toStdString());
    });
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
