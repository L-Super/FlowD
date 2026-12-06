#include "GuiLanguage.h"
#include "AppConfig.h"

#include <QCoreApplication>
#include <QLocale>
#include <QPointer>
#include <QTranslator>

#include <memory>

namespace {

bool usesChinese(const QString& language)
{
    if (language != u"system")
        return language == u"zh-CN";

    for (const auto& tag : QLocale::system().uiLanguages()) {
        switch (QLocale(tag).language()) {
        case QLocale::Chinese: return true;
        case QLocale::English: return false;
        default: break;
        }
    }
    return false;
}

} // namespace

QString savedGuiLanguage()
{
    return QString::fromStdString(AppConfig::instance().getBasic<std::string>("language").value_or("system"));
}

bool applyGuiLanguage(const QString& language)
{
    static QPointer<QTranslator> translator;
    if (!usesChinese(language)) {
        // English is the source language, so it does not need a catalog.
        if (translator) {
            QCoreApplication::removeTranslator(translator);
            delete translator.data();
        }
        return true;
    }
    if (translator)
        return true;

    auto catalog = std::make_unique<QTranslator>(QCoreApplication::instance());
    if (!catalog->load(":/i18n/FlowD_zh-CN.qm") ||
        !QCoreApplication::installTranslator(catalog.get())) {
        qWarning("Cannot load the FlowD Chinese translation catalog");
        return false;
    }
    translator = catalog.release();
    return true;
}
