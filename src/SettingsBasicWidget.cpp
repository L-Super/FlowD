#include "SettingsBasicWidget.h"
#include "ui_SettingsBasicWidget.h"

#include <QEvent>
#include <QFileDialog>
#include <QSignalBlocker>
#include <QStandardPaths>

#include "AppConfig.h"
#include "GuiLanguage.h"
#include "GuiTheme.h"
#include "core/DownloadService.h"

#include <limits>

SettingsBasicWidget::SettingsBasicWidget(QWidget* parent) : QWidget(parent), ui(new Ui::SettingsBasicWidget)
{
    ui->setupUi(this);
    ui->threadCountSpinBox->setRange(1, std::numeric_limits<int>::max());

    ui->languageComboBox->addItem(tr("System Language"), QString{"system"});
    ui->languageComboBox->addItem("简体中文", QString{"zh-CN"});
    ui->languageComboBox->addItem("English", QString{"en"});
    ui->styleComboBox->setItemData(0, static_cast<int>(GuiTheme::System));
    ui->styleComboBox->setItemData(1, static_cast<int>(GuiTheme::Light));
    ui->styleComboBox->setItemData(2, static_cast<int>(GuiTheme::Dark));
    ui->savePathLineEdit->setPlaceholderText(QStandardPaths::writableLocation(QStandardPaths::DownloadLocation));

    initSettings();

    connect(ui->styleComboBox, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (index < 0)
            return;
        const int value = ui->styleComboBox->itemData(index).toInt();
        if (applyGuiTheme(static_cast<GuiTheme>(value))) {
            AppConfig::instance().setBasic("style", value);
        } else {
            const QSignalBlocker blocker(ui->styleComboBox);
            ui->styleComboBox->setCurrentIndex(ui->styleComboBox->findData(static_cast<int>(savedGuiTheme())));
        }
    });
    connect(ui->languageComboBox, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (index < 0)
            return;
        const auto language = ui->languageComboBox->itemData(index).toString();
        if (applyGuiLanguage(language)) {
            AppConfig::instance().setBasic("language", language.toStdString());
        } else {
            const QSignalBlocker blocker(ui->languageComboBox);
            ui->languageComboBox->setCurrentIndex(ui->languageComboBox->findData(savedGuiLanguage()));
        }
    });
    connect(ui->autoStartupCheckBox, &QCheckBox::toggled, this,
            [](bool checked) { AppConfig::instance().setBasic("auto_startup", checked); });
    connect(ui->autoContinueCheckBox, &QCheckBox::toggled, this,
            [](bool checked) { AppConfig::instance().setBasic("auto_continue", checked); });
    connect(ui->notifyOnFinishedCheckBox, &QCheckBox::toggled, this,
            [](bool checked) { AppConfig::instance().setBasic("notify_on_finished", checked); });
    connect(ui->autoUpgradeCheckBox, &QCheckBox::toggled, this,
            [](bool checked) { AppConfig::instance().setBasic("auto_upgrade", checked); });
    connect(ui->threadCountSpinBox, &QSpinBox::valueChanged, this,
            [](int value) { AppConfig::instance().setBasic("thread_count", value); });
    connect(ui->selectPathButton, &QPushButton::clicked, this, [this] {
        QString defaultPath = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
        QString selectedPath =
            QFileDialog::getExistingDirectory(this, tr("Select a folder for file saving"), defaultPath);
        if (!selectedPath.isEmpty() && defaultPath != selectedPath) {
            ui->savePathLineEdit->setText(QDir::toNativeSeparators(selectedPath));
            AppConfig::instance().setBasic("save_path", selectedPath.toStdString());
        }
    });

    // TODO: when leave this widget, check it weather be changed, if changed, save it
}

SettingsBasicWidget::~SettingsBasicWidget()
{
    delete ui;
}

void SettingsBasicWidget::changeEvent(QEvent* event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::LanguageChange) {
        const QSignalBlocker themeBlocker(ui->styleComboBox);
        const QSignalBlocker languageBlocker(ui->languageComboBox);
        ui->retranslateUi(this);
        ui->languageComboBox->setItemText(0, tr("System Language"));
    }
}

void SettingsBasicWidget::initSettings()
{
    ui->styleComboBox->setCurrentIndex(ui->styleComboBox->findData(static_cast<int>(savedGuiTheme())));
    ui->languageComboBox->setCurrentIndex(ui->languageComboBox->findData(savedGuiLanguage()));

    auto autoStartup = AppConfig::instance().getBasic<bool>("auto_startup");
    if (autoStartup.has_value()) {
        ui->autoStartupCheckBox->setChecked(autoStartup.value());
    }

    auto autoContinue = AppConfig::instance().getBasic<bool>("auto_continue");
    if (autoContinue.has_value()) {
        ui->autoContinueCheckBox->setChecked(autoContinue.value());
    }

    auto savePath = AppConfig::instance().getBasic<std::string>("save_path");
    if (savePath.has_value()) {
        ui->savePathLineEdit->setText(QString::fromStdString(savePath.value()));
    }

    auto notifyOnFinished = AppConfig::instance().getBasic<bool>("notify_on_finished");
    if (notifyOnFinished.has_value()) {
        ui->notifyOnFinishedCheckBox->setChecked(notifyOnFinished.value());
    }

    auto autoUpgrade = AppConfig::instance().getBasic<bool>("auto_upgrade");
    if (autoUpgrade.has_value()) {
        ui->autoUpgradeCheckBox->setChecked(autoUpgrade.value());
    }

    const auto threadCount = AppConfig::instance().getBasic<int>("thread_count").value_or(flowd::DownloadOptions{}.workers);
    ui->threadCountSpinBox->setValue(threadCount);
}
