#include "AppConfig.h"
#include "Logger.hpp"
#include "AppPaths.h"

#include <QFile>
#include <QSaveFile>

AppConfig::AppConfig() : filepath(utils::AppPaths::instance().settingsFilePath()) { load(); }

AppConfig::~AppConfig() = default;

void AppConfig::load()
{
    QFile file(filepath);
    if (!file.exists())
        return;
    if (!file.open(QIODevice::ReadOnly)) {
        spdlog::warn("Could not open application settings");
        return;
    }
    const auto bytes = file.readAll();
    const auto parsed = json::parse(bytes.begin(), bytes.end(), nullptr, false);
    if (parsed.is_object())
        data_ = parsed;
    else if (!bytes.trimmed().isEmpty())
        spdlog::warn("Could not read application settings as JSON");
}

void AppConfig::save()
{
    QSaveFile file(filepath);
    const auto data = QByteArray::fromStdString(data_.dump(2));
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit())
        spdlog::error("Could not save application settings");
}
