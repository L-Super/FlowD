#include "LoginStartup.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>

QString setOpenAtLogin(bool enabled)
{
    const auto executable = QCoreApplication::applicationFilePath();
#ifdef Q_OS_WIN
    QSettings run(R"(HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Run)",
                  QSettings::NativeFormat);
    if (enabled)
        run.setValue("FlowD", QStringLiteral("\"%1\"").arg(QDir::toNativeSeparators(executable)));
    else
        run.remove("FlowD");
    run.sync();
    return run.status() == QSettings::NoError ? QString{} : QObject::tr("Could not write the login startup registry entry.");
#else
#ifdef Q_OS_MAC
    const auto path = QDir::home().filePath("Library/LaunchAgents/io.github.l-super.flowd.plist");
    const auto contents = QStringLiteral(
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<plist version=\"1.0\"><dict>"
        "<key>Label</key><string>io.github.l-super.flowd</string>"
        "<key>ProgramArguments</key><array><string>%1</string></array>"
        "<key>RunAtLoad</key><true/></dict></plist>\n").arg(executable.toHtmlEscaped());
#else
    const auto path = QDir(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation))
                          .filePath("autostart/flowd.desktop");
    // Desktop Entry Exec uses both command argument and string escaping.
    auto argument = executable;
    for (const auto character : QStringLiteral("\\\"$`"))
        argument.replace(character, QStringLiteral("\\") + character);
    argument.replace(u'%', QStringLiteral("%%"));
    argument.replace(u'\\', QStringLiteral("\\\\"));
    argument.replace(u'\n', QStringLiteral("\\n")).replace(u'\r', QStringLiteral("\\r"));
    const auto contents = QStringLiteral("[Desktop Entry]\nType=Application\nName=FlowD\nExec=\"%1\"\n").arg(argument);
#endif
    if (!enabled) {
        QFile file(path);
        return !file.exists() || file.remove() ? QString{} : file.errorString();
    }
    if (!QDir().mkpath(QFileInfo(path).absolutePath()))
        return QObject::tr("Could not create the login startup directory.");
    QSaveFile file(path);
    const auto bytes = contents.toUtf8();
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit())
        return file.errorString();
    return {};
#endif
}
