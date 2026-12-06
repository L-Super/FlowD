//
// Created by LMR on 25-3-1.
//

#include "SystemAppearance.h"

#if defined(Q_OS_WIN)
    #include <QLibrary>
    #include <windows.h>
#elif defined(Q_OS_LINUX)
// #include <gtk/gtk.h>
#elif defined(Q_OS_MAC)
    #include "MacSystemTheme.h"
#endif

namespace utils {
bool isSystemThemeDark()
{
    bool dark = false;
#if defined(Q_OS_WIN)
    typedef LONG(WINAPI * tRegGetValueW)(HKEY, LPCWSTR, LPCWSTR, DWORD, LPDWORD, PVOID, LPDWORD);
    auto pRegGetValueW = tRegGetValueW(QLibrary::resolve("advapi32", "RegGetValueW"));

    if (pRegGetValueW) {
        DWORD value;
        DWORD size = sizeof(value);
        if (pRegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                          L"AppsUseLightTheme", RRF_RT_DWORD, nullptr, &value, &size) == ERROR_SUCCESS)
            dark = (value == 0);
    }
#elif defined(Q_OS_LINUX)
    // note: it's needs gtk lib, support on the Linux in the future
    // GtkSettings* settings = gtk_settings_get_default();
    // gchar* theme_name;
    // g_object_get(settings, "gtk-theme-name", &theme_name, nullptr);
    // dark = QString(theme_name).endsWith("Dark", Qt::CaseInsensitive);
#elif defined(Q_OS_MAC)
    dark = mac::isSystemThemeDark();
#endif
    return dark;
}

} // namespace utils