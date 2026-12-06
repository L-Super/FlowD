#include "GuiTheme.h"
#include "AppConfig.h"
#include "MainWindow.h"
#include "utils/SystemAppearance.h"

#include <QApplication>
#include <QFile>
#include <QIcon>
#include <QPainter>
#include <QPalette>
#include <QStyle>
#include <QStyleHints>
#include <QSvgRenderer>
#include <QToolButton>

namespace {

bool darkTheme = false;
GuiTheme activeTheme = GuiTheme::System;

struct ThemeColors {
    const char *canvas, *sidebar, *surface, *field, *ink, *muted, *disabled, *line, *control, *indicator;
    const char *hover, *pressed, *tint, *tintInk, *accent, *accentHover, *accentDown, *focus, *selection;
    const char *track, *progress, *chevron, *chevronUp;
};

constexpr ThemeColors lightColors {
    "#fcfcfd", "#f3f4f5", "#ffffff", "#f5f6f7", "#222327", "#5a5e66", "#868b94",
    "#e1e3e7", "#c7cbd1", "#767c86", "#eef0f2", "#e2e4e8", "#e9eaed", "#34363b",
    "#34363b", "#292b30", "#212328", "#606774", "#34363b", "#e9eaed", "#34363b",
    ":/resources/icons/white/chevron.svg", ":/resources/icons/white/chevron-up.svg"
};

constexpr ThemeColors darkColors {
    "#151c29", "#111825", "#1e2839", "#192233", "#edf3ff", "#afbed6", "#8696b1",
    "#324058", "#4d5f7a", "#7e8fa9", "#2a384f", "#334461", "#243b61", "#c5dbff",
    "#255bc4", "#2b62ca", "#204fa9", "#8ebaff", "#285bac", "#303e55", "#82aefc",
    ":/resources/icons/black/chevron.svg", ":/resources/icons/black/chevron-up.svg"
};

QPalette themePalette(const ThemeColors& colors)
{
    QPalette palette = QApplication::style()->standardPalette();
    for (const auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText, QPalette::ToolTipText}) {
        palette.setColor(role, QColor(colors.ink));
        palette.setColor(QPalette::Disabled, role, QColor(colors.disabled));
    }
    palette.setColor(QPalette::Window, QColor(colors.canvas));
    palette.setColor(QPalette::Base, QColor(colors.surface));
    palette.setColor(QPalette::AlternateBase, QColor(colors.field));
    palette.setColor(QPalette::Button, QColor(colors.surface));
    palette.setColor(QPalette::ToolTipBase, QColor(colors.surface));
    palette.setColor(QPalette::Highlight, QColor(colors.selection));
    palette.setColor(QPalette::HighlightedText, Qt::white);
    palette.setColor(QPalette::PlaceholderText, QColor(colors.muted));
    return palette;
}

QString withThemeColors(QString style, const ThemeColors& colors)
{
    struct Token { const char* name; const char* ThemeColors::*color; };
    static constexpr Token tokens[] = {
        {"@canvas@", &ThemeColors::canvas}, {"@sidebar@", &ThemeColors::sidebar}, {"@surface@", &ThemeColors::surface},
        {"@field@", &ThemeColors::field}, {"@ink@", &ThemeColors::ink}, {"@muted@", &ThemeColors::muted},
        {"@disabled@", &ThemeColors::disabled}, {"@line@", &ThemeColors::line}, {"@control@", &ThemeColors::control},
        {"@indicator@", &ThemeColors::indicator}, {"@hover@", &ThemeColors::hover}, {"@pressed@", &ThemeColors::pressed},
        {"@tint@", &ThemeColors::tint}, {"@tintInk@", &ThemeColors::tintInk}, {"@accent@", &ThemeColors::accent},
        {"@accentHover@", &ThemeColors::accentHover}, {"@accentDown@", &ThemeColors::accentDown},
        {"@focus@", &ThemeColors::focus}, {"@selection@", &ThemeColors::selection}, {"@track@", &ThemeColors::track},
        {"@progress@", &ThemeColors::progress}, {"@chevron@", &ThemeColors::chevron}, {"@chevronUp@", &ThemeColors::chevronUp},
    };
    for (const auto& [name, member] : tokens)
        style.replace(QLatin1StringView(name), QLatin1StringView(colors.*member));
    return style;
}

QIcon sidebarIcon(const QString& path, int size, const QColor& color)
{
    QSvgRenderer svg(path);
    if (!svg.isValid()) {
        qWarning("Cannot load FlowD icon: %s", qPrintable(path));
        return {};
    }
    QIcon icon;
    for (const int scale : {1, 2, 3}) {
        QPixmap pixmap(size * scale, size * scale);
        pixmap.setDevicePixelRatio(scale);
        pixmap.fill(Qt::transparent);
        QPainter painter(&pixmap);
        svg.render(&painter, QRectF(0, 0, size, size));
        painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
        painter.fillRect(QRect(0, 0, size, size), color);
        painter.end();
        icon.addPixmap(pixmap);
    }
    return icon;
}

} // namespace

void applySidebarIcons(MainWindow& window)
{
    const QString folder = ":/resources/icons/white/";
    struct SidebarButton { const char* name; const char* icon; int size; bool primary = false; };
    static constexpr SidebarButton buttons[] = {
        {"menuToolButton", "menu.svg", 19}, {"newDownloadToolButton", "new.svg", 18, true},
        {"downloadListToolButton", "downloadlist.svg", 19}, {"settingsToolButton", "settings.svg", 19},
        {"helpToolButton", "help.svg", 19},
    };
    const auto& colors = darkTheme ? darkColors : lightColors;
    for (const auto& [name, file, size, primary] : buttons) {
        if (auto* button = window.findChild<QToolButton*>(name)) {
            button->setIconSize(QSize(size, size));
            const QColor color(primary ? "#ffffff" : colors.ink);
            button->setIcon(sidebarIcon(folder + file, size, color));
        }
    }
}

GuiTheme savedGuiTheme()
{
    const auto value = AppConfig::instance().getBasic<AppConfig::json>("style");
    if (!value || !value->is_number_integer())
        return GuiTheme::System;
    if (*value == static_cast<int>(GuiTheme::Light))
        return GuiTheme::Light;
    if (*value == static_cast<int>(GuiTheme::Dark))
        return GuiTheme::Dark;
    return GuiTheme::System;
}

namespace {

Qt::ColorScheme colorScheme(GuiTheme theme)
{
    switch (theme) {
    case GuiTheme::Light: return Qt::ColorScheme::Light;
    case GuiTheme::Dark: return Qt::ColorScheme::Dark;
    case GuiTheme::System: return Qt::ColorScheme::Unknown; // Clear any override.
    }
    return Qt::ColorScheme::Unknown;
}

bool systemIsDark()
{
    const auto scheme = QGuiApplication::styleHints()->colorScheme();
    return scheme == Qt::ColorScheme::Unknown ? utils::isSystemThemeDark() : scheme == Qt::ColorScheme::Dark;
}

bool isDark(GuiTheme theme)
{
    return theme == GuiTheme::Dark || (theme == GuiTheme::System && systemIsDark());
}

bool applyThemeColors(bool dark)
{
    QFile qss(dark ? ":/qss/resources/style/style_black.qss" : ":/qss/resources/style/style_white.qss");
    QFile widgets(":/qss/resources/style/widgets.qss");
    if (!widgets.open(QIODevice::ReadOnly) || !qss.open(QIODevice::ReadOnly)) {
        qWarning("Cannot load FlowD widget stylesheets");
        return false;
    }
    darkTheme = dark;
    const auto& colors = dark ? darkColors : lightColors;
    qApp->setPalette(themePalette(colors));
    qApp->setStyleSheet(withThemeColors(QString::fromUtf8(widgets.readAll()) + QString::fromUtf8(qss.readAll()), colors));
    for (auto* window : QApplication::topLevelWidgets()) {
        if (auto* main = qobject_cast<MainWindow*>(window))
            applySidebarIcons(*main);
    }
    return true;
}

} // namespace

void applySavedGuiTheme()
{
    applyGuiTheme(savedGuiTheme());
}

bool applyGuiTheme(GuiTheme theme)
{
    auto* hints = QGuiApplication::styleHints();
    static const auto connection = QObject::connect(hints, &QStyleHints::colorSchemeChanged, qApp, [] {
        // Reapply after Qt finishes updating the platform palette.
        applyThemeColors(isDark(activeTheme));
    }, Qt::QueuedConnection);
    Q_UNUSED(connection);

    hints->setColorScheme(colorScheme(theme));
    if (!applyThemeColors(isDark(theme))) {
        hints->setColorScheme(colorScheme(activeTheme));
        return false;
    }
    activeTheme = theme;
    return true;
}
