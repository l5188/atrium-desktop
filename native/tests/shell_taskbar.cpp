#include "shell/games.h"
#include "shell/shell_taskbar.h"
#include "shell/task_model.h"
#include "shell/task_rules.h"

#include <gtest/gtest.h>

#include <thread>
#include <vector>

namespace {

int RunResponsiveProbe(bool pump, UINT timeoutMs, ULONGLONG& elapsedMs)
{
    HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HWND hwnd = nullptr;
    std::thread worker([&ready, &stop, &hwnd, pump] {
        hwnd = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
        MSG msg{};
        if (pump)
            PeekMessageW(&msg, nullptr, 0, 0, PM_NOREMOVE);
        SetEvent(ready);
        while (pump && MsgWaitForMultipleObjectsEx(1, &stop, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE) == WAIT_OBJECT_0 + 1)
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
                DispatchMessageW(&msg);
        if (!pump)
            WaitForSingleObject(stop, 10000);
        DestroyWindow(hwnd);
    });
    const bool created = WaitForSingleObject(ready, 5000) == WAIT_OBJECT_0 && hwnd != nullptr;
    const ULONGLONG start = GetTickCount64();
    const bool ok = created && atrium::WindowResponsive(hwnd, timeoutMs);
    elapsedMs = GetTickCount64() - start;
    SetEvent(stop);
    worker.join();
    for (HANDLE h : {ready, stop})
        CloseHandle(h);
    if (!created)
        return -1;
    return ok ? 1 : 0;
}

TEST(ShellTaskbarTest, WindowResponsiveAndIconicSet)
{
    ULONGLONG elapsed = 0;
    EXPECT_FALSE(atrium::WindowResponsive(nullptr, 50)) << "shell_taskbar WindowResponsive check failed";
    EXPECT_EQ(RunResponsiveProbe(true, 1000, elapsed), 1) << "shell_taskbar WindowResponsive check failed (" << elapsed << " ms)";
    EXPECT_EQ(RunResponsiveProbe(false, 150, elapsed), 0) << "shell_taskbar WindowResponsive check failed (" << elapsed << " ms)";
    EXPECT_GE(elapsed, 100ULL) << "shell_taskbar WindowResponsive check failed (" << elapsed << " ms)";
    EXPECT_LT(elapsed, 1000ULL) << "shell_taskbar WindowResponsive check failed (" << elapsed << " ms)";

    const HWND a = reinterpret_cast<HWND>(uintptr_t{0x101}), b = reinterpret_cast<HWND>(uintptr_t{0x202});
    EXPECT_FALSE(atrium::IconicSetChanged({a, b}, {b, a})) << "shell_taskbar IconicSetChanged check failed";
    EXPECT_TRUE(atrium::IconicSetChanged({a}, {a, b})) << "shell_taskbar IconicSetChanged check failed";
    EXPECT_TRUE(atrium::IconicSetChanged({a, b}, {a})) << "shell_taskbar IconicSetChanged check failed";
}

TEST(ShellTaskbarTest, GamePredicates)
{
    const RECT mon{0, 0, 1920, 1080}, work{0, 0, 1920, 1040}, negMon{-1920, 0, 0, 1080};
    EXPECT_TRUE(atrium::IsFullscreenGameBounds(mon, mon, WS_POPUP, false)) << "shell_taskbar IsFullscreenGameBounds check failed";
    EXPECT_TRUE(atrium::IsFullscreenGameBounds(mon, mon, WS_POPUP, true)) << "shell_taskbar IsFullscreenGameBounds check failed";
    EXPECT_TRUE(atrium::IsFullscreenGameBounds(negMon, negMon, WS_POPUP, false)) << "shell_taskbar IsFullscreenGameBounds check failed";
    EXPECT_FALSE(atrium::IsFullscreenGameBounds(work, mon, WS_OVERLAPPEDWINDOW, true)) << "shell_taskbar IsFullscreenGameBounds check failed";
    EXPECT_FALSE(atrium::IsFullscreenGameBounds(mon, mon, WS_OVERLAPPEDWINDOW, true)) << "shell_taskbar IsFullscreenGameBounds check failed";
    EXPECT_FALSE(atrium::IsFullscreenGameBounds(work, mon, WS_OVERLAPPEDWINDOW, false)) << "shell_taskbar IsFullscreenGameBounds check failed";

    EXPECT_TRUE(atrium::IsGamePidCacheValid(1000, 3000, 2, 2)) << "shell_taskbar IsGamePidCacheValid check failed";
    EXPECT_FALSE(atrium::IsGamePidCacheValid(3000, 3000, 2, 2)) << "shell_taskbar IsGamePidCacheValid check failed";
    EXPECT_FALSE(atrium::IsGamePidCacheValid(1000, 3000, 1, 2)) << "shell_taskbar IsGamePidCacheValid check failed";
}

TEST(ShellTaskbarTest, PendingRestoresAndHiddenWindows)
{
    const HWND a = reinterpret_cast<HWND>(uintptr_t{0x101});
    EXPECT_EQ(atrium::ClassifyWindowShow(false, false, false), atrium::WindowShow::Gone) << "shell_taskbar ClassifyWindowShow check failed";
    EXPECT_EQ(atrium::ClassifyWindowShow(true, false, false), atrium::WindowShow::Minimized) << "shell_taskbar ClassifyWindowShow check failed";
    EXPECT_EQ(atrium::ClassifyWindowShow(true, true, true), atrium::WindowShow::Minimized) << "shell_taskbar ClassifyWindowShow check failed";
    EXPECT_EQ(atrium::ClassifyWindowShow(true, true, false), atrium::WindowShow::Shown) << "shell_taskbar ClassifyWindowShow check failed";

    std::vector<atrium::PendingRestore> pending{{a, 2000}};
    auto ready = atrium::TakeRestored(pending, 500, [](HWND) { return atrium::ClassifyWindowShow(true, false, false); });
    EXPECT_TRUE(ready.empty()) << "shell_taskbar hidden pending restore dropped early";
    EXPECT_EQ(pending.size(), 1u) << "shell_taskbar hidden pending restore dropped early";

    ready = atrium::TakeRestored(pending, 1000, [](HWND) { return atrium::ClassifyWindowShow(true, true, false); });
    ASSERT_EQ(ready.size(), 1u) << "shell_taskbar shown pending restore not raised";
    EXPECT_EQ(ready[0], a) << "shell_taskbar shown pending restore not raised";
    EXPECT_TRUE(pending.empty()) << "shell_taskbar shown pending restore not raised";

    // Up again but still at the minimized spot (#269): waited for, then brought up if it stays there (#176).
    EXPECT_TRUE(atrium::AtMinimizedSpot({-32000, -32000, -31686, -31950})) << "shell_taskbar settling restore check failed";
    EXPECT_FALSE(atrium::AtMinimizedSpot({-1500, 100, -500, 700})) << "shell_taskbar settling restore check failed";
    EXPECT_EQ(atrium::ClassifyWindowShow(true, true, false, true), atrium::WindowShow::Settling) << "shell_taskbar settling restore check failed";
    EXPECT_EQ(atrium::ClassifyWindowShow(true, true, true, true), atrium::WindowShow::Minimized) << "shell_taskbar settling restore check failed";

    pending = {{a, 2000}};
    ready = atrium::TakeRestored(pending, 500, [](HWND) { return atrium::WindowShow::Settling; });
    EXPECT_TRUE(ready.empty()) << "shell_taskbar settling window raised before it is in place";
    EXPECT_EQ(pending.size(), 1u) << "shell_taskbar settling window raised before it is in place";

    ready = atrium::TakeRestored(pending, 2000, [](HWND) { return atrium::WindowShow::Settling; });
    ASSERT_EQ(ready.size(), 1u) << "shell_taskbar window left at the minimized spot not raised at its time";
    EXPECT_EQ(ready[0], a) << "shell_taskbar window left at the minimized spot not raised at its time";
    EXPECT_TRUE(pending.empty()) << "shell_taskbar window left at the minimized spot not raised at its time";

    pending = {{a, 2000}};
    ready = atrium::TakeRestored(pending, 2000, [](HWND) { return atrium::WindowShow::Minimized; });
    EXPECT_TRUE(ready.empty()) << "shell_taskbar minimized pending restore not dropped at its time";
    EXPECT_TRUE(pending.empty()) << "shell_taskbar minimized pending restore not dropped at its time";

    EXPECT_TRUE(atrium::IsSystemHelperWindowClass(L"IME")) << "shell_taskbar IsSystemHelperWindowClass check failed";
    EXPECT_TRUE(atrium::IsSystemHelperWindowClass(L"MSCTFIME UI")) << "shell_taskbar IsSystemHelperWindowClass check failed";
    EXPECT_TRUE(atrium::IsSystemHelperWindowClass(L"GDI+ Window")) << "shell_taskbar IsSystemHelperWindowClass check failed";
    EXPECT_FALSE(atrium::IsSystemHelperWindowClass(L"Notepad")) << "shell_taskbar IsSystemHelperWindowClass check failed";

    EXPECT_FALSE(atrium::IsHiddenMainWindowCandidate(false, false, WS_OVERLAPPEDWINDOW, 0, false, false, L"App", L"MainWnd"))
        << "shell_taskbar IsHiddenMainWindowCandidate check failed";
    EXPECT_FALSE(atrium::IsHiddenMainWindowCandidate(false, false, WS_OVERLAPPEDWINDOW, 0, true, true, L"App", L"MainWnd"))
        << "shell_taskbar IsHiddenMainWindowCandidate check failed";
    EXPECT_FALSE(atrium::IsHiddenMainWindowCandidate(false, false, WS_OVERLAPPEDWINDOW, 0, true, false, L"", L"MainWnd"))
        << "shell_taskbar IsHiddenMainWindowCandidate check failed";
    EXPECT_FALSE(atrium::IsHiddenMainWindowCandidate(false, false, WS_OVERLAPPEDWINDOW, 0, true, false, L"Default IME", L"IME"))
        << "shell_taskbar IsHiddenMainWindowCandidate check failed";
    EXPECT_FALSE(atrium::IsHiddenMainWindowCandidate(false, false, WS_OVERLAPPEDWINDOW, 0, true, false, L"MSCTFIME UI", L"MSCTFIME UI"))
        << "shell_taskbar IsHiddenMainWindowCandidate check failed";
    EXPECT_FALSE(atrium::IsHiddenMainWindowCandidate(false, false, WS_OVERLAPPEDWINDOW, 0, true, false, L"GDI+ Window", L"GDI+ Window"))
        << "shell_taskbar IsHiddenMainWindowCandidate check failed";
    EXPECT_TRUE(atrium::IsHiddenMainWindowCandidate(false, false, WS_OVERLAPPEDWINDOW, 0, true, false, L"Main Window", L"AppFrame"))
        << "shell_taskbar IsHiddenMainWindowCandidate check failed";

    const std::vector<atrium::HiddenWindow> hidden{
        {{0, 0, 1200, 800}, WS_OVERLAPPEDWINDOW, 0, false, false, false, true, false},
        {{0, 0, 1200, 800}, WS_OVERLAPPEDWINDOW, 0, false, true, true, true, false},
        {{0, 0, 1200, 800}, WS_OVERLAPPEDWINDOW, 0, false, true, false, false, false},
        {{0, 0, 1200, 800}, WS_OVERLAPPEDWINDOW, 0, false, true, false, true, true},
    };
    EXPECT_EQ(atrium::PickHiddenMainWindow(hidden), -1) << "shell_taskbar PickHiddenMainWindow accepted invalid candidate";
}

TEST(ShellTaskbarTest, ModalRestoreAndActivation)
{
    using atrium::ClickOpensWindowPicker;
    using atrium::DecideWindowRestoreMethod;
    using atrium::SelectActivationTarget;
    using atrium::WindowRestoreMethod;
    EXPECT_FALSE(ClickOpensWindowPicker(0)) << "shell_taskbar ClickOpensWindowPicker check failed";
    EXPECT_FALSE(ClickOpensWindowPicker(1)) << "shell_taskbar ClickOpensWindowPicker check failed";
    EXPECT_TRUE(ClickOpensWindowPicker(2)) << "shell_taskbar ClickOpensWindowPicker check failed";
    EXPECT_TRUE(ClickOpensWindowPicker(3)) << "shell_taskbar ClickOpensWindowPicker check failed";

    EXPECT_EQ(DecideWindowRestoreMethod(false, true, false, false), WindowRestoreMethod::None) << "shell_taskbar DecideWindowRestoreMethod check failed";
    EXPECT_EQ(DecideWindowRestoreMethod(false, false, true, true), WindowRestoreMethod::None) << "shell_taskbar DecideWindowRestoreMethod check failed";
    EXPECT_EQ(DecideWindowRestoreMethod(true, true, false, false), WindowRestoreMethod::SysCommand) << "shell_taskbar DecideWindowRestoreMethod check failed";
    EXPECT_EQ(DecideWindowRestoreMethod(true, true, false, true), WindowRestoreMethod::SysCommand) << "shell_taskbar DecideWindowRestoreMethod check failed";
    EXPECT_EQ(DecideWindowRestoreMethod(true, false, false, false), WindowRestoreMethod::AsyncRestore)
        << "shell_taskbar DecideWindowRestoreMethod check failed";
    EXPECT_EQ(DecideWindowRestoreMethod(true, false, false, true), WindowRestoreMethod::AsyncShowMaximized)
        << "shell_taskbar DecideWindowRestoreMethod check failed";
    EXPECT_EQ(DecideWindowRestoreMethod(true, true, true, false), WindowRestoreMethod::AsyncRestore) << "shell_taskbar DecideWindowRestoreMethod check failed";
    EXPECT_EQ(DecideWindowRestoreMethod(true, false, true, true), WindowRestoreMethod::AsyncShowMaximized)
        << "shell_taskbar DecideWindowRestoreMethod check failed";

    const HWND owner = reinterpret_cast<HWND>(uintptr_t{0x101});
    const HWND modal = reinterpret_cast<HWND>(uintptr_t{0x202});
    const HWND popup = reinterpret_cast<HWND>(uintptr_t{0x303});
    EXPECT_EQ(SelectActivationTarget(owner, false, {modal, true, true}, {popup, true, false}), modal) << "shell_taskbar SelectActivationTarget check failed";
    EXPECT_EQ(SelectActivationTarget(owner, false, {modal, false, true}, {popup, true, true}), popup) << "shell_taskbar SelectActivationTarget check failed";
    EXPECT_EQ(SelectActivationTarget(owner, false, {owner, true, true}, {popup, true, true}), popup) << "shell_taskbar SelectActivationTarget check failed";
    EXPECT_EQ(SelectActivationTarget(owner, false, {modal, true, false}, {popup, false, true}), owner) << "shell_taskbar SelectActivationTarget check failed";
    EXPECT_EQ(SelectActivationTarget(owner, true, {modal, true, true}, {owner, true, true}), owner) << "shell_taskbar SelectActivationTarget check failed";
    EXPECT_EQ(SelectActivationTarget(owner, true, {modal, true, true}, {popup, true, true}), popup) << "shell_taskbar SelectActivationTarget check failed";
    EXPECT_EQ(SelectActivationTarget(owner, true, {modal, true, true}, {popup, true, false}), owner) << "shell_taskbar SelectActivationTarget check failed";
}

TEST(ShellTaskbarTest, WebAppAndLauncherMatching)
{
    std::wstring exe, args;
    const std::wstring cmd = L"\"C:\\Program Files\\Google\\Chrome\\Application\\chrome_proxy.exe\" --profile-directory=Default --app-id=hnpfj";
    EXPECT_TRUE(atrium::SplitCommandLine(cmd, exe, args)) << "shell_taskbar SplitCommandLine quoted check failed";
    EXPECT_EQ(exe, L"C:\\Program Files\\Google\\Chrome\\Application\\chrome_proxy.exe") << "shell_taskbar SplitCommandLine quoted check failed";
    EXPECT_EQ(args, L"--profile-directory=Default --app-id=hnpfj") << "shell_taskbar SplitCommandLine quoted check failed";

    EXPECT_TRUE(atrium::SplitCommandLine(L"C:\\Tools\\app.exe --flag=1", exe, args)) << "shell_taskbar SplitCommandLine edge check failed";
    EXPECT_EQ(exe, L"C:\\Tools\\app.exe") << "shell_taskbar SplitCommandLine edge check failed";
    EXPECT_EQ(args, L"--flag=1") << "shell_taskbar SplitCommandLine edge check failed";
    EXPECT_TRUE(atrium::SplitCommandLine(L"  \"C:\\Path\\app.exe\"  ", exe, args)) << "shell_taskbar SplitCommandLine edge check failed";
    EXPECT_EQ(exe, L"C:\\Path\\app.exe") << "shell_taskbar SplitCommandLine edge check failed";
    EXPECT_TRUE(args.empty()) << "shell_taskbar SplitCommandLine edge check failed";
    EXPECT_FALSE(atrium::SplitCommandLine(L"   ", exe, args)) << "shell_taskbar SplitCommandLine edge check failed";
    EXPECT_TRUE(exe.empty()) << "shell_taskbar SplitCommandLine edge check failed";
    EXPECT_TRUE(args.empty()) << "shell_taskbar SplitCommandLine edge check failed";

    std::wstring iconPath;
    int iconIndex = -1;
    EXPECT_TRUE(atrium::ParseIconResource(L"\"C:\\Users\\u\\Web Applications\\_crx_abc\\WhatsApp.ico\",0", iconPath, iconIndex))
        << "shell_taskbar ParseIconResource check failed";
    EXPECT_EQ(iconPath, L"C:\\Users\\u\\Web Applications\\_crx_abc\\WhatsApp.ico") << "shell_taskbar ParseIconResource check failed";
    EXPECT_EQ(iconIndex, 0) << "shell_taskbar ParseIconResource check failed";
    EXPECT_TRUE(atrium::ParseIconResource(L"C:\\Windows\\System32\\imageres.dll,-101", iconPath, iconIndex)) << "shell_taskbar ParseIconResource check failed";
    EXPECT_EQ(iconPath, L"C:\\Windows\\System32\\imageres.dll") << "shell_taskbar ParseIconResource check failed";
    EXPECT_EQ(iconIndex, -101) << "shell_taskbar ParseIconResource check failed";
    EXPECT_TRUE(atrium::ParseIconResource(L"C:\\Icons\\app.ico", iconPath, iconIndex)) << "shell_taskbar ParseIconResource check failed";
    EXPECT_EQ(iconPath, L"C:\\Icons\\app.ico") << "shell_taskbar ParseIconResource check failed";
    EXPECT_EQ(iconIndex, 0) << "shell_taskbar ParseIconResource check failed";
    EXPECT_TRUE(atrium::ParseIconResource(L"C:\\Folder,With,Commas\\app.ico", iconPath, iconIndex)) << "shell_taskbar ParseIconResource check failed";
    EXPECT_EQ(iconPath, L"C:\\Folder,With,Commas\\app.ico") << "shell_taskbar ParseIconResource check failed";
    EXPECT_EQ(iconIndex, 0) << "shell_taskbar ParseIconResource check failed";

    EXPECT_TRUE(atrium::IsHostRelaunchIcon(L"")) << "shell_taskbar IsHostRelaunchIcon check failed";
    EXPECT_TRUE(atrium::IsHostRelaunchIcon(L"C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe,0"))
        << "shell_taskbar IsHostRelaunchIcon check failed";
    EXPECT_TRUE(atrium::IsHostRelaunchIcon(L"\"C:\\Users\\u\\AppData\\Local\\Microsoft\\Edge\\User Data\\Default\\Edge Profile.ico\",0"))
        << "shell_taskbar IsHostRelaunchIcon check failed";
    EXPECT_FALSE(atrium::IsHostRelaunchIcon(L"\"C:\\Users\\u\\Web Applications\\_crx_abc\\WhatsApp.ico\",0"))
        << "shell_taskbar IsHostRelaunchIcon check failed";

    const std::wstring kso = L"C:\\Users\\u\\AppData\\Local\\Kingsoft\\WPS Office\\ksolaunch.exe";
    const std::wstring wpsVer = L"C:\\Users\\u\\AppData\\Local\\Kingsoft\\WPS Office\\12.1.0.1234\\office6\\wps.exe";
    const std::wstring wpsOfficeVer2 = L"C:\\Users\\u\\AppData\\Local\\Kingsoft\\WPS Office\\12.1.0.9999\\office6\\wpsoffice.exe";
    const std::wstring etVer = L"C:\\Users\\u\\AppData\\Local\\Kingsoft\\WPS Office\\12.1.0.1234\\office6\\et.exe";
    const std::wstring wppVer = L"C:\\Users\\u\\AppData\\Local\\Kingsoft\\WPS Office\\12.1.0.1234\\office6\\wpp.exe";
    const std::wstring pdfVer = L"C:\\Users\\u\\AppData\\Local\\Kingsoft\\WPS Office\\12.1.0.1234\\office6\\wpspdf.exe";
    EXPECT_TRUE(atrium::PinMatchesSubdirLauncherExe(kso, wpsVer)) << "shell_taskbar PinMatchesSubdirLauncherExe positive check failed";
    EXPECT_TRUE(atrium::PinMatchesSubdirLauncherExe(kso, wpsOfficeVer2)) << "shell_taskbar PinMatchesSubdirLauncherExe positive check failed";
    EXPECT_TRUE(atrium::PinMatchesSubdirLauncherExe(kso, etVer)) << "shell_taskbar PinMatchesSubdirLauncherExe positive check failed";
    EXPECT_TRUE(atrium::PinMatchesSubdirLauncherExe(kso, wppVer)) << "shell_taskbar PinMatchesSubdirLauncherExe positive check failed";
    EXPECT_TRUE(atrium::PinMatchesSubdirLauncherExe(kso, pdfVer)) << "shell_taskbar PinMatchesSubdirLauncherExe positive check failed";
    EXPECT_TRUE(atrium::PinMatchesSubdirLauncherExe(wpsVer, wpsOfficeVer2)) << "shell_taskbar PinMatchesSubdirLauncherExe positive check failed";

    EXPECT_FALSE(atrium::PinMatchesSubdirLauncherExe(kso, L"C:\\Users\\u\\AppData\\Local\\Kingsoft\\WPS Office\\12.1.0.1234\\cloud\\wpscloudsvr.exe"))
        << "shell_taskbar PinMatchesSubdirLauncherExe negative check failed";
    EXPECT_FALSE(atrium::PinMatchesSubdirLauncherExe(kso, L"C:\\Users\\u\\AppData\\Local\\Kingsoft\\WPS Office\\other.exe"))
        << "shell_taskbar PinMatchesSubdirLauncherExe negative check failed";
    EXPECT_FALSE(atrium::PinMatchesSubdirLauncherExe(kso, L"D:\\Other\\WPS Office\\12.1.0.1234\\office6\\wps.exe"))
        << "shell_taskbar PinMatchesSubdirLauncherExe negative check failed";
    EXPECT_FALSE(atrium::PinMatchesSubdirLauncherExe(L"C:\\Program Files\\Google\\Chrome\\Application\\chrome.exe",
                                                     L"C:\\Program Files\\Google\\Chrome\\Application\\chrome_proxy.exe"))
        << "shell_taskbar PinMatchesSubdirLauncherExe negative check failed";

    EXPECT_TRUE(atrium::IsInSubdirectory(L"c:\\apps\\netdisk\\baidunetdisk.exe", L"c:\\apps\\netdisk\\module\\browserengine\\baidunetdiskunite.exe"))
        << "shell_taskbar IsInSubdirectory check failed";
    EXPECT_TRUE(atrium::IsInSubdirectory(L"c:\\program files\\netease\\gameviewer\\gameviewerlauncher.exe",
                                         L"c:\\program files\\netease\\gameviewer\\bin\\gameviewer.exe"))
        << "shell_taskbar IsInSubdirectory check failed";
    EXPECT_FALSE(atrium::IsInSubdirectory(L"c:\\apps\\foo\\foo.exe", L"c:\\apps\\foo\\bar.exe")) << "shell_taskbar IsInSubdirectory check failed";
    EXPECT_FALSE(atrium::IsInSubdirectory(L"c:\\apps\\foo\\foo.exe", L"c:\\apps\\foobar\\sub\\foo.exe")) << "shell_taskbar IsInSubdirectory check failed";
    EXPECT_FALSE(atrium::IsInSubdirectory(L"c:\\apps\\foo\\sub\\foo.exe", L"c:\\apps\\foo\\foo.exe")) << "shell_taskbar IsInSubdirectory check failed";
    EXPECT_FALSE(atrium::IsInSubdirectory(L"foo.exe", L"c:\\apps\\foo\\foo.exe")) << "shell_taskbar IsInSubdirectory check failed";

    EXPECT_TRUE(atrium::StemsSharePrefix(L"baidunetdisk", L"baidunetdiskunite")) << "shell_taskbar StemsSharePrefix check failed";
    EXPECT_TRUE(atrium::StemsSharePrefix(L"gameviewerlauncher", L"gameviewer")) << "shell_taskbar StemsSharePrefix check failed";
    EXPECT_FALSE(atrium::StemsSharePrefix(L"app", L"apphelper")) << "shell_taskbar StemsSharePrefix check failed";
    EXPECT_FALSE(atrium::StemsSharePrefix(L"steam", L"eldenring")) << "shell_taskbar StemsSharePrefix check failed";
    EXPECT_FALSE(atrium::StemsSharePrefix(L"steam", L"launcher")) << "shell_taskbar StemsSharePrefix check failed";
    EXPECT_FALSE(atrium::StemsSharePrefix(L"epicgameslauncher", L"fortniteclient-win64-shipping")) << "shell_taskbar StemsSharePrefix check failed";
    EXPECT_FALSE(atrium::StemsSharePrefix(L"uu_launcher", L"gameviewer")) << "shell_taskbar StemsSharePrefix check failed";

    const std::wstring gvBin = L"C:\\Program Files\\Netease\\GameViewer\\bin\\GameViewer.exe";
    EXPECT_TRUE(atrium::PinMatchesSubdirLauncherExe(L"C:\\Program Files\\Netease\\GameViewer\\GameViewerLauncher.exe", gvBin))
        << "shell_taskbar #220 UU Remote launcher matching failed";
    EXPECT_TRUE(atrium::PinMatchesSubdirLauncherExe(L"C:\\Program Files\\Netease\\GameViewer\\GameViewer.exe", gvBin))
        << "shell_taskbar #220 UU Remote launcher matching failed";
    EXPECT_TRUE(atrium::PinMatchesSubdirLauncherExe(L"C:\\Program Files\\Netease\\GameViewer\\UU_Launcher.exe", gvBin))
        << "shell_taskbar #220 UU Remote launcher matching failed";
    EXPECT_TRUE(atrium::PinMatchesSubdirLauncherExe(L"C:\\Program Files\\Netease\\GameViewer\\bin\\GameViewerLauncher.exe", gvBin))
        << "shell_taskbar #220 UU Remote launcher matching failed";
    EXPECT_FALSE(atrium::PinMatchesSubdirLauncherExe(L"C:\\Program Files\\Netease\\GameViewer\\UU_Launcher.exe",
                                                     L"C:\\Program Files\\Netease\\GameViewer\\bin\\CrashReportHelper.exe"))
        << "shell_taskbar #220 UU Remote launcher matching failed";
    EXPECT_FALSE(atrium::PinMatchesSubdirLauncherExe(L"C:\\Program Files\\Netease\\GameViewer\\bin\\GameViewer.exe",
                                                     L"C:\\Program Files\\Netease\\GameViewer\\bin\\GameViewerLauncher.exe"))
        << "shell_taskbar #220 UU Remote launcher matching failed";

    const auto desktopUnpinned = atrium::detail::BuildLaunchPlan(nullptr, {}, L"E:\\ComfyUI-aki-v3\\launcher.exe", L"e:\\comfyui-aki-v3\\launcher.exe");
    if (!desktopUnpinned) {
        ADD_FAILURE() << "shell_taskbar #247 unpinned desktop BuildLaunchPlan working dir check failed";
        return;
    }
    EXPECT_EQ(desktopUnpinned->dir, L"E:\\ComfyUI-aki-v3") << "shell_taskbar #247 unpinned desktop BuildLaunchPlan working dir check failed";

    const std::wstring pwaCmd = L"\"C:\\Chrome\\chrome_proxy.exe\" --profile-directory=Default --app-id=hnpfj";
    const auto unpinnedPlan = atrium::detail::BuildLaunchPlan(nullptr, L"Chrome._crx_hnpfj", L"C:\\Chrome\\chrome.exe", L"chrome._crx_hnpfj", pwaCmd);
    if (!unpinnedPlan) {
        ADD_FAILURE() << "shell_taskbar unpinned PWA BuildLaunchPlan failed";
        return;
    }
    EXPECT_EQ(unpinnedPlan->file, L"C:\\Chrome\\chrome_proxy.exe") << "shell_taskbar unpinned PWA BuildLaunchPlan failed";
    EXPECT_EQ(unpinnedPlan->args, L"--profile-directory=Default --app-id=hnpfj") << "shell_taskbar unpinned PWA BuildLaunchPlan failed";
    EXPECT_EQ(unpinnedPlan->dir, L"C:\\Chrome") << "shell_taskbar unpinned PWA BuildLaunchPlan failed";

    const atrium::PinnedApp savedWeb{L"WhatsApp", L"C:\\Chrome\\chrome_proxy.exe", L"--profile-directory=Default --app-id=hnpfj", L"Chrome._crx_hnpfj"};
    const auto savedPlan = atrium::detail::BuildLaunchPlan(&savedWeb, {}, {}, L"chrome._crx_hnpfj");
    if (!savedPlan) {
        ADD_FAILURE() << "shell_taskbar saved PWA BuildLaunchPlan failed";
        return;
    }
    EXPECT_EQ(savedPlan->file, L"C:\\Chrome\\chrome_proxy.exe") << "shell_taskbar saved PWA BuildLaunchPlan failed";
    EXPECT_EQ(savedPlan->args, L"--profile-directory=Default --app-id=hnpfj") << "shell_taskbar saved PWA BuildLaunchPlan failed";

    const atrium::PinnedApp legacyBrokenPin{L"WhatsApp", L"C:\\Chrome\\chrome.exe", {}, L"Chrome._crx_hnpfj"};
    const auto legacyRelaunchPlan = atrium::detail::BuildLaunchPlan(&legacyBrokenPin, {}, {}, L"chrome._crx_hnpfj", pwaCmd);
    if (!legacyRelaunchPlan) {
        ADD_FAILURE() << "shell_taskbar legacy PWA BuildLaunchPlan fallback failed";
        return;
    }
    EXPECT_EQ(legacyRelaunchPlan->file, L"C:\\Chrome\\chrome_proxy.exe") << "shell_taskbar legacy PWA BuildLaunchPlan fallback failed";
    EXPECT_EQ(legacyRelaunchPlan->args, L"--profile-directory=Default --app-id=hnpfj") << "shell_taskbar legacy PWA BuildLaunchPlan fallback failed";

    const auto legacyAppsFolderPlan = atrium::detail::BuildLaunchPlan(&legacyBrokenPin, {}, {}, L"chrome._crx_hnpfj");
    if (!legacyAppsFolderPlan) {
        ADD_FAILURE() << "shell_taskbar legacy PWA BuildLaunchPlan fallback failed";
        return;
    }
    EXPECT_EQ(legacyAppsFolderPlan->file, L"shell:AppsFolder\\Chrome._crx_hnpfj") << "shell_taskbar legacy PWA BuildLaunchPlan fallback failed";

    EXPECT_FALSE(atrium::AllowsMultipleWindows(legacyBrokenPin)) << "shell_taskbar AllowsMultipleWindows PWA check failed";
    EXPECT_FALSE(atrium::AllowsMultipleWindows(atrium::PinnedApp{L"Web", L"C:\\Chrome\\chrome.exe", L"--app-id=abc", {}}))
        << "shell_taskbar AllowsMultipleWindows PWA check failed";
    EXPECT_TRUE(atrium::AllowsMultipleWindows(atrium::PinnedApp{L"Chrome", L"C:\\Chrome\\chrome.exe", {}, {}}))
        << "shell_taskbar AllowsMultipleWindows PWA check failed";
}

TEST(ShellTaskbarTest, CloseWindowDecision)
{
    using atrium::CloseAction;
    using atrium::DecideCloseWindow;
    EXPECT_EQ(DecideCloseWindow(WS_POPUP, false, false, static_cast<UINT>(-1)), CloseAction::SendWmClose) << "shell_taskbar DecideCloseWindow check failed";
    EXPECT_EQ(DecideCloseWindow(WS_OVERLAPPED | WS_CAPTION, true, false, MF_BYCOMMAND), CloseAction::SendWmClose)
        << "shell_taskbar DecideCloseWindow check failed";
    EXPECT_EQ(DecideCloseWindow(WS_OVERLAPPEDWINDOW, true, false, MF_DISABLED), CloseAction::SkipDisabled) << "shell_taskbar DecideCloseWindow check failed";
    EXPECT_EQ(DecideCloseWindow(WS_OVERLAPPEDWINDOW, true, false, MF_GRAYED), CloseAction::SkipDisabled) << "shell_taskbar DecideCloseWindow check failed";
    EXPECT_EQ(DecideCloseWindow(WS_OVERLAPPEDWINDOW, true, false, MF_ENABLED), CloseAction::PostSysCommandClose)
        << "shell_taskbar DecideCloseWindow check failed";
    EXPECT_EQ(DecideCloseWindow(WS_OVERLAPPEDWINDOW, true, false, static_cast<UINT>(-1)), CloseAction::PostSysCommandClose)
        << "shell_taskbar DecideCloseWindow check failed";
    EXPECT_EQ(DecideCloseWindow(WS_OVERLAPPEDWINDOW, true, true, MF_GRAYED), CloseAction::PostSysCommandClose)
        << "shell_taskbar DecideCloseWindow check failed";
    EXPECT_EQ(DecideCloseWindow(WS_POPUP | WS_SYSMENU, false, false, MF_GRAYED), CloseAction::PostSysCommandClose)
        << "shell_taskbar DecideCloseWindow check failed";
}

TEST(ShellTaskbarTest, OverlayWindowFiltering)
{
    EXPECT_FALSE(atrium::HasAppFrameStyle(WS_POPUP | WS_BORDER, 0)) << "shell_taskbar HasAppFrameStyle check failed";
    EXPECT_TRUE(atrium::HasAppFrameStyle(WS_CAPTION, 0)) << "shell_taskbar HasAppFrameStyle check failed";
    EXPECT_TRUE(atrium::HasAppFrameStyle(WS_POPUP | WS_THICKFRAME, 0)) << "shell_taskbar HasAppFrameStyle check failed";
    EXPECT_TRUE(atrium::HasAppFrameStyle(WS_POPUP | WS_MINIMIZEBOX, 0)) << "shell_taskbar HasAppFrameStyle check failed";
    EXPECT_TRUE(atrium::HasAppFrameStyle(WS_POPUP, WS_EX_APPWINDOW)) << "shell_taskbar HasAppFrameStyle check failed";

    EXPECT_FALSE(atrium::IsHiddenMainWindowCandidate(false, false, WS_POPUP, WS_EX_TOPMOST, true, false, L"Claude", L"Chrome_WidgetWin_1"))
        << "shell_taskbar hidden overlay filtering check failed";
    EXPECT_FALSE(atrium::IsHiddenMainWindowCandidate(false, false, WS_POPUP, 0, true, false, L"Overlay", L"AppFrame"))
        << "shell_taskbar hidden overlay filtering check failed";
    EXPECT_FALSE(atrium::IsHiddenMainWindowCandidate(false, false, WS_OVERLAPPEDWINDOW, WS_EX_NOACTIVATE, true, false, L"Panel", L"AppFrame"))
        << "shell_taskbar hidden overlay filtering check failed";
    EXPECT_FALSE(atrium::IsHiddenMainWindowCandidate(false, false, WS_CHILD | WS_CAPTION, 0, true, false, L"Child", L"AppFrame"))
        << "shell_taskbar hidden overlay filtering check failed";
    EXPECT_FALSE(atrium::IsHiddenMainWindowCandidate(false, false, WS_OVERLAPPEDWINDOW, WS_EX_TRANSPARENT | WS_EX_LAYERED, true, false, L"Ghost", L"AppFrame"))
        << "shell_taskbar hidden overlay filtering check failed";
    EXPECT_TRUE(atrium::IsHiddenMainWindowCandidate(false, false, WS_POPUP | WS_THICKFRAME, 0, true, false, L"Main", L"AppFrame"))
        << "shell_taskbar hidden overlay filtering check failed";
    EXPECT_TRUE(atrium::IsHiddenMainWindowCandidate(false, false, WS_POPUP | WS_MINIMIZEBOX, 0, true, false, L"Main", L"AppFrame"))
        << "shell_taskbar hidden overlay filtering check failed";
    EXPECT_TRUE(atrium::IsHiddenMainWindowCandidate(false, false, WS_POPUP, WS_EX_APPWINDOW, true, false, L"Main", L"AppFrame"))
        << "shell_taskbar hidden overlay filtering check failed";

    const std::vector<atrium::HiddenWindow> overlays{
        {{0, 0, 1134, 361}, WS_POPUP, WS_EX_TOPMOST, false, true, false, true, false},
        {{0, 0, 1200, 800}, WS_POPUP, 0, false, true, false, true, false},
        {{0, 0, 1200, 800}, WS_OVERLAPPEDWINDOW, WS_EX_NOACTIVATE, false, true, false, true, false},
        {{0, 0, 1200, 800}, WS_CHILD | WS_CAPTION, 0, false, true, false, true, false},
        {{0, 0, 1200, 800}, WS_OVERLAPPEDWINDOW, WS_EX_TRANSPARENT | WS_EX_LAYERED, false, true, false, true, false},
    };
    const std::vector<atrium::HiddenWindow> withCustomChrome{
        {{0, 0, 1134, 361}, WS_POPUP, WS_EX_TOPMOST, false, true, false, true, false},
        {{0, 0, 1200, 800}, WS_POPUP | WS_THICKFRAME, 0, false, true, false, true, false},
    };
    EXPECT_EQ(atrium::PickHiddenMainWindow(overlays), -1) << "shell_taskbar PickHiddenMainWindow overlay check failed";
    EXPECT_EQ(atrium::PickHiddenMainWindow(withCustomChrome), 1) << "shell_taskbar PickHiddenMainWindow overlay check failed";

    EXPECT_FALSE(atrium::IsVisibleAppWindowCandidate(WS_OVERLAPPEDWINDOW, 0, false, true, 800, 600))
        << "shell_taskbar IsVisibleAppWindowCandidate check failed";
    EXPECT_FALSE(atrium::IsVisibleAppWindowCandidate(WS_OVERLAPPEDWINDOW, 0, false, false, 90, 50)) << "shell_taskbar IsVisibleAppWindowCandidate check failed";
    EXPECT_FALSE(atrium::IsVisibleAppWindowCandidate(WS_OVERLAPPEDWINDOW, WS_EX_TRANSPARENT | WS_EX_LAYERED, false, false, 800, 600))
        << "shell_taskbar IsVisibleAppWindowCandidate check failed";
    EXPECT_FALSE(atrium::IsVisibleAppWindowCandidate(WS_POPUP, WS_EX_TOPMOST, false, false, 1134, 361))
        << "shell_taskbar IsVisibleAppWindowCandidate check failed";
    EXPECT_TRUE(atrium::IsVisibleAppWindowCandidate(WS_OVERLAPPEDWINDOW, WS_EX_TOPMOST, false, false, 800, 600))
        << "shell_taskbar IsVisibleAppWindowCandidate check failed";
}

TEST(ShellTaskbarTest, PackagedManifestSelection)
{
    const char* claudeXml = "<Applications>"
                            "<Application Id=\"QuickEntry\" Executable=\"app\\Claude.exe\" EntryPoint=\"Windows.FullTrustApplication\">"
                            "<uap:VisualElements DisplayName=\"Claude Quick Entry\" AppListEntry=\"none\" />"
                            "</Application>"
                            "<Application Id=\"Claude\" Executable=\"app\\Claude.exe\" EntryPoint=\"Windows.FullTrustApplication\">"
                            "<uap:VisualElements DisplayName=\"Claude\" Square150x150Logo=\"Assets\\Logo.png\" />"
                            "</Application>"
                            "</Applications>";
    const char* selfClosingXml = "<Applications>"
                                 "<Application Id=\"Stub\" Executable=\"app\\Other.exe\" />"
                                 "<Application Id=\"Hidden\" Executable=\"app\\Helper.exe\">"
                                 "<uap3:VisualElements DisplayName=\"Hidden\" AppListEntry=\"none\" />"
                                 "</Application>"
                                 "</Applications>";
    const char* normalizedXml = "<Applications>"
                                "<Application Id=\"Hidden\" Executable=\"./app/Claude.exe\">"
                                "<uap3:VisualElements AppListEntry=\"none\" />"
                                "</Application>"
                                "<Application Id=\"Visible\" Executable=\".\\APP/Claude.exe\">"
                                "<uap3:VisualElements DisplayName=\"Claude\" />"
                                "</Application>"
                                "</Applications>";
    const char* allHiddenXml = "<Applications>"
                               "<Application Id=\"OtherHidden\" Executable=\"app\\Other.exe\"><uap:VisualElements AppListEntry=\"none\" /></Application>"
                               "<Application Id=\"MainHidden\" Executable=\"app\\Claude.exe\"><uap:VisualElements AppListEntry=\"none\" /></Application>"
                               "</Applications>";
    EXPECT_EQ(atrium::SelectPackagedAppIdFromManifest(claudeXml, "app\\Claude.exe"), "Claude") << "shell_taskbar SelectPackagedAppIdFromManifest check failed";
    EXPECT_EQ(atrium::SelectPackagedAppIdFromManifest(selfClosingXml, "app\\Missing.exe"), "Stub")
        << "shell_taskbar SelectPackagedAppIdFromManifest check failed";
    EXPECT_EQ(atrium::SelectPackagedAppIdFromManifest(normalizedXml, ".\\app\\Claude.exe"), "Visible")
        << "shell_taskbar SelectPackagedAppIdFromManifest check failed";
    EXPECT_EQ(atrium::SelectPackagedAppIdFromManifest(allHiddenXml, "app\\Claude.exe"), "MainHidden")
        << "shell_taskbar SelectPackagedAppIdFromManifest check failed";
    EXPECT_EQ(atrium::SelectPackagedAppIdFromManifest(allHiddenXml, "app\\Missing.exe"), "OtherHidden")
        << "shell_taskbar SelectPackagedAppIdFromManifest check failed";
}

} // namespace
