#include "WindowsVersion.h"

#if defined(Q_OS_WIN)
#include <QLibrary>
#include <windows.h>

namespace utils {

bool isWinXOrGreater(DWORD major_version, DWORD minor_version, DWORD build_number)
{
    bool is_win_x_or_greater = false;

    typedef NTSTATUS(WINAPI * tRtlGetVersion)(LPOSVERSIONINFOEXW);
    tRtlGetVersion pRtlGetVersion = tRtlGetVersion(QLibrary::resolve("ntdll", "RtlGetVersion"));

    if (pRtlGetVersion) {
        OSVERSIONINFOEXW os_info;
        memset(&os_info, 0, sizeof(OSVERSIONINFOEXW));
        os_info.dwOSVersionInfoSize = sizeof(OSVERSIONINFOEXW);
        auto status = pRtlGetVersion(&os_info);
        if (status == 0) {
            is_win_x_or_greater = (os_info.dwMajorVersion >= major_version && os_info.dwMinorVersion >= minor_version &&
                                   os_info.dwBuildNumber >= build_number);
        }
    }

    return is_win_x_or_greater;
}

bool isWin11OrGreater()
{
    bool is_win_11_or_greater = isWinXOrGreater(10, 0, 22000);

    return is_win_11_or_greater;
}

} // namespace utils
#endif
