#include "shell/system_search.h"

#include "shell/app_catalog_rules.h"

#include <shlwapi.h>

#include <algorithm>
#include <set>
#include <string_view>

namespace atrium {
namespace {

struct MainPage {
    std::wstring_view page;
    std::wstring_view aliases;
};

constexpr MainPage kMainPages[] = {
    {L"SettingsPageAbout", L"About system 系统信息"},
    {L"SettingsPageActivate", L"Activation 激活"},
    {L"SettingsPageAppsDefaults", L"Default apps 默认程序"},
    {L"SettingsPageAppsNotifications", L"Notifications 通知"},
    {L"SettingsPageAudio", L"Sound audio 声音 音量"},
    {L"SettingsPageBackground", L"Background wallpaper 壁纸"},
    {L"SettingsPageClipboard", L"Clipboard 剪贴板"},
    {L"SettingsPageColors", L"Colors 颜色"},
    {L"SettingsPageDevices", L"Bluetooth 蓝牙"},
    {L"SettingsPageDevicesPrinters", L"Printers scanners 打印机"},
    {L"SettingsPageDevicesTouchpad", L"Touchpad 触摸板"},
    {L"SettingsPageEaseOfAccessKeyboard", L"Keyboard accessibility 屏幕键盘"},
    {L"SettingsPageEaseOfAccessMagnifier", L"Magnifier 放大镜"},
    {L"SettingsPageFonts", L"Fonts 字体"},
    {L"SettingsPageGameMode", L"Game mode 游戏模式"},
    {L"SettingsPageInstalledApps", L"Installed apps uninstall 卸载应用"},
    {L"SettingsPageLockScreen", L"Lock screen 锁屏"},
    {L"SettingsPageMultiTasking", L"Multitasking 多任务"},
    {L"SettingsPageNetworkEthernet", L"Ethernet 以太网"},
    {L"SettingsPageNetworkManageAdapterOptions", L"Network adapters 网络适配器"},
    {L"SettingsPageNetworkMobileHotspot", L"Mobile hotspot 热点"},
    {L"SettingsPageNetworkProxy", L"Proxy 代理"},
    {L"SettingsPageNetworkVPN", L"VPN"},
    {L"SettingsPageNetworkWiFi", L"WiFi WLAN 无线网络"},
    {L"SettingsPageOptionalFeatures", L"Optional features 可选功能"},
    {L"SettingsPageOtherUsers", L"Users accounts 用户账户"},
    {L"SettingsPagePCSystemBluetooth", L"Bluetooth 蓝牙"},
    {L"SettingsPagePCSystemDeviceSettings", L"Mouse 鼠标"},
    {L"SettingsPagePCSystemDisplay", L"Display monitor 显示 屏幕 分辨率"},
    {L"SettingsPagePowerAndBattery", L"Power battery sleep 电源 电池 睡眠"},
    {L"SettingsPagePrivacyMicrophone", L"Microphone permissions 麦克风权限"},
    {L"SettingsPagePrivacyWebcam", L"Camera permissions 摄像头权限"},
    {L"SettingsPageRemoteDesktop", L"Remote desktop 远程桌面"},
    {L"SettingsPageRestoreMusUpdate", L"Windows update 更新"},
    {L"SettingsPageRestoreRestore", L"Recovery reset 恢复 重置"},
    {L"SettingsPageSearchIndex", L"Search index 搜索 索引"},
    {L"SettingsPageSignInOptions", L"Sign in password 登录 密码"},
    {L"SettingsPageStart", L"Start menu 开始菜单"},
    {L"SettingsPageStartup", L"Startup 启动应用"},
    {L"SettingsPageStorageSenseStorageOverview", L"Storage 存储"},
    {L"SettingsPageTaskbar", L"Taskbar 任务栏"},
    {L"SettingsPageThemes", L"Themes 主题"},
    {L"SettingsPageTimeRegionDateTime", L"Date time 日期 时间"},
    {L"SettingsPageTimeRegionLanguage", L"Language region 语言 区域"},
    {L"SettingsPageWindowsDefender", L"Windows security 安全中心"},
};

bool CommonTool(const CatalogApp& app)
{
    const auto file = FoldCatalogText(PathFindFileNameW(app.target.c_str()));
    for (const auto* exe : {L"regedit.exe", L"msinfo32.exe", L"msconfig.exe", L"resmon.exe", L"perfmon.exe", L"cleanmgr.exe", L"dfrgui.exe", L"mdsched.exe",
                            L"systempropertiesadvanced.exe", L"systempropertiesprotection.exe", L"optionalfeatures.exe"})
        if (file == exe)
            return true;
    if (file == L"rundll32.exe")
        return FoldCatalogText(app.args) == L"sysdm.cpl,editenvironmentvariables";
    const auto args = FoldCatalogText(app.args);
    constexpr const wchar_t* kConsoleFiles[] = {L"services.msc", L"eventvwr.msc", L"compmgmt.msc", L"taskschd.msc", L"wf.msc", L"devmgmt.msc", L"diskmgmt.msc"};
    return std::ranges::any_of(kConsoleFiles, [&](const wchar_t* msc) { return file == msc || (file == L"mmc.exe" && args.find(msc) != std::wstring::npos); });
}

std::wstring SearchIdentity(const CatalogApp& app)
{
    const auto target = NormalizeCatalogPath(app.target);
    const auto aumid = FoldCatalogText(app.aumid);
    const auto workDir = NormalizeCatalogPath(ResolveCatalogWorkingDir(app.workDir, app.target.empty() ? app.id : app.target, true));
    if ((target == L"ms-settings:bluetooth" && app.args.empty()) || (aumid == system_search_detail::kSettingsApp && app.args == L"page=SettingsPageDevices"))
        return L"ms-settings:bluetooth\n\n" + workDir;
    // A desktop shortcut's AUMID is window identity metadata; its target is
    // what also identifies the equivalent search-only system action.
    if (!aumid.empty() && (app.searchOnly || target.empty()))
        return aumid + L"\n" + app.args + L"\n" + workDir;
    return (target.empty() ? NormalizeCatalogPath(app.id) : target) + L"\n" + app.args + L"\n" + workDir;
}

bool IsFallbackSearchEntry(const CatalogApp& app) { return app.searchOnly && IsCatalogDrivePath(app.id) && FoldCatalogText(app.id).ends_with(L".exe"); }

} // namespace

std::wstring MainSettingsAliases(std::wstring_view page)
{
    for (const auto& entry : kMainPages)
        if (entry.page == page)
            return std::wstring(entry.aliases);
    return {};
}

bool IsPrimarySystemSearchApp(const CatalogApp& app)
{
    if (!app.searchOnly)
        return true;
    if (app.id.starts_with(L"system-setting:AAA_SettingsPage")) {
        if (app.target == L"ms-settings:bluetooth")
            return true;
        return app.args.starts_with(L"page=") && app.args.find(L'&') == std::wstring::npos &&
               !MainSettingsAliases(std::wstring_view(app.args).substr(5)).empty();
    }
    if (app.id.starts_with(L"::{")) {
        const auto id = FoldCatalogText(app.id);
        constexpr const wchar_t* kControlPanels[] = {
            L"{025a5937-a6be-4686-a844-36fe4bec8b6d}", L"{1206f5f1-0569-412c-8fec-3204630dfb70}", L"{4026492f-2f69-46b8-b9bf-5654fc07e423}",
            L"{6c8eec18-8d75-41b2-a177-8831d59d2d50}", L"{6dfd7c5c-2451-11d3-a299-00c04f8ef6af}", L"{725be8f7-668e-4c7b-8f90-46bdb0936430}",
            L"{74246bfc-4c96-11d0-abef-0020af6b0b7a}", L"{7b81be6a-ce2b-4676-a29e-eb907a5126c5}", L"{87d66a43-7b11-4a28-9811-c86ee395acf7}",
            L"{8e908fc9-becc-40f6-915b-f4ca0e70d03d}", L"{a3dd4f92-658a-410f-84fd-6fbbbef2fffe}", L"{f2ddfc82-8f12-4cdd-b7dc-d4fe1425aa4d}"};
        return std::ranges::any_of(kControlPanels, [&](const wchar_t* guid) { return id.ends_with(guid); });
    }
    return CommonTool(app);
}

void DeduplicateSystemSearchResults(std::vector<CatalogApp>& apps)
{
    std::set<std::wstring> seen;
    std::set<std::wstring> indexed;
    // Ordinary shortcuts remain distinct, but represent their system aliases
    // even when a matching alias sorted ahead of them.
    for (const auto& app : apps)
        if (!app.searchOnly)
            seen.insert(SearchIdentity(app));
        else if (!IsFallbackSearchEntry(app))
            indexed.insert(SearchIdentity(app));
    std::erase_if(apps, [&](const auto& app) {
        if (!app.searchOnly)
            return false;
        const auto identity = SearchIdentity(app);
        // Keep Windows' localized XML, Shell or shortcut name when a synthetic
        // executable recovery entry happens to sort ahead of it.
        return (IsFallbackSearchEntry(app) && indexed.contains(identity)) || !seen.insert(identity).second;
    });
}

void FilterHiddenSystemSearchResults(std::vector<CatalogApp>& results, const std::vector<CatalogApp>& fullCatalog, const std::vector<std::wstring>& hiddenIds)
{
    if (hiddenIds.empty())
        return;
    const std::set<std::wstring> hidden(hiddenIds.begin(), hiddenIds.end());
    std::set<std::wstring> identities;
    for (const auto& app : fullCatalog)
        if (hidden.contains(app.id))
            identities.insert(SearchIdentity(app));
    std::erase_if(results, [&](const auto& app) { return hidden.contains(app.id) || (app.searchOnly && identities.contains(SearchIdentity(app))); });
}

} // namespace atrium
