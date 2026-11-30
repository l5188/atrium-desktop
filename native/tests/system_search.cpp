#include "shell/system_search.h"
#include "ui/start_menu_sort.h"

#include <shlwapi.h>
#include <winrt/base.h>

#include <algorithm>
#include <iostream>

using namespace atrium;
using namespace atrium::system_search_detail;

namespace {
int g_failures = 0;
void Check(bool ok, const char* message)
{
    if (!ok) {
        std::cerr << "FAIL: " << message << '\n';
        ++g_failures;
    }
}

std::vector<CatalogApp> Parse(const std::string& xml, const SettingNames& names = {})
{
    winrt::com_ptr<IStream> stream;
    stream.attach(SHCreateMemStream(reinterpret_cast<const BYTE*>(xml.data()), UINT(xml.size())));
    return ReadSettingsXml(stream.get(), names, L"C:\\Windows");
}

const std::string kXml = R"xml(<PCSettings>
<SearchableContent><Filename>AAA_SettingsPageDevices</Filename><SettingIdentity><SettingPaths><Path>
<PageID>SettingsPageDevices</PageID><GroupID>BluetoothDevices</GroupID>
</Path></SettingPaths></SettingIdentity><SettingInformation><Description>蓝牙设置</Description>
<HighKeywords>Bluetooth; wireless devices</HighKeywords></SettingInformation></SearchableContent>
<SearchableContent><Filename>AccountEnvironment</Filename><ApplicationInformation>
<DeepLink>%windir%\system32\rundll32.exe sysdm.cpl,EditEnvironmentVariables</DeepLink>
</ApplicationInformation><SettingInformation><Description>账户环境变量</Description></SettingInformation></SearchableContent>
<SearchableContent><Filename>Sound</Filename><ApplicationInformation><DeepLink>Microsoft.Sound\2</DeepLink>
</ApplicationInformation><SettingInformation><Description>声音</Description></SettingInformation></SearchableContent>
</PCSettings>)xml";

std::string MainPageXml()
{
    auto xml = kXml;
    const std::string group = "<GroupID>BluetoothDevices</GroupID>";
    xml.erase(xml.find(group), group.size());
    return xml;
}

void CheckParsingAndLaunch()
{
    const auto apps = Parse(kXml);
    Check(apps.size() == 3, "Modern settings and classic control-panel actions are indexed");
    if (apps.size() != 3)
        return;
    const auto modern = CatalogLaunchRequest(apps[0]);
    Check(modern.kind == LaunchTargetKind::AppUserModelId && modern.target == kSettingsApp, "Modern setting activates Settings app");
    Check(modern.parameters == L"page=SettingsPageDevices&target=BluetoothDevices", "Page and control target survive parsing");
    const auto classic = CatalogLaunchRequest(apps[1]);
    Check(classic.kind == LaunchTargetKind::Executable && classic.parameters == L"sysdm.cpl,EditEnvironmentVariables",
          "Classic command keeps its arguments separate from its executable");
    Check(CatalogLaunchRequest(apps[2]).parameters == L"/name Microsoft.Sound /page 2", "Canonical control-panel name and tab are preserved");
    const auto primary = Parse(MainPageXml());
    for (const auto* query : {L"蓝牙", L"ly", L"BLUETOOTH"})
        Check(AppCatalog::Matches(primary[0], query), "Main pages match their localized names, initials and focused English aliases");
    Check(!AppCatalog::Matches(primary[0], L"wireless"), "Broad OS keywords do not inflate search results");
    Check(!AppCatalog::Matches(apps[0], L"蓝牙"), "Individual groups remain launchable for pins but stay out of search");
    Check(!AppCatalog::Matches(apps[0], L"unrelated-tool"), "Unrelated queries do not match");
    Check(SystemSearchIconTarget(apps[0]).starts_with(L"shell:AppsFolder\\"), "Modern settings use the Settings app icon");
    auto legacyXml = kXml;
    const auto page = legacyXml.find("SettingsPageDevices", legacyXml.find("<PageID>"));
    legacyXml.replace(page, std::string("SettingsPageDevices").size(), "SettingsPagePCSystemBluetooth");
    const auto legacy = Parse(legacyXml);
    Check(!legacy.empty() && CatalogLaunchRequest(legacy[0]).target == L"ms-settings:bluetooth" &&
              CatalogLaunchRequest(legacy[0]).kind == LaunchTargetKind::Uri,
          "Legacy Bluetooth page uses a supported URI instead of silently opening Home");
}

void CheckIndexFilteringAndFallback()
{
    SettingNames names{true, {{L"AAA_SettingsPageDevices", {L"本机蓝牙设置", L"配对耳机"}}}};
    const auto apps = Parse(MainPageXml(), names);
    Check(apps.size() == 1 && apps[0].name == L"本机蓝牙设置", "Active OS index filters unavailable settings and supplies localized names");
    if (!apps.empty())
        Check(!AppCatalog::Matches(apps[0], L"配对耳机"), "Broad cached OS synonyms are ignored");
    const auto nodes = Parse(R"xml(<PCSettings><SearchableContent><Filename>Display</Filename><SettingIdentity><SettingPaths><Path>
<Node Type="Page">SettingsPageDisplay</Node><Node Type="Group">DisplayScaling</Node></Path></SettingPaths></SettingIdentity>
<SettingInformation><Description>显示 &amp; 缩放</Description></SettingInformation></SearchableContent></PCSettings>)xml");
    Check(nodes.size() == 1 && nodes[0].args == L"page=SettingsPageDisplay&target=DisplayScaling" && nodes[0].name == L"显示 & 缩放",
          "New Node-based XML and escaped text are supported without the optional database");
    Check(Parse(kXml.substr(0, kXml.size() - 10)).empty(), "Malformed XML does not publish a partial index");
    Check(Parse("<!DOCTYPE a [<!ENTITY x SYSTEM 'file:///C:/secret'>]><PCSettings>&x;</PCSettings>").empty(), "External entities are prohibited");
}

void CheckMergingAndAllApps()
{
    CatalogApp existing{L"Existing tool", L"existing-id", {}, L"C:\\Windows\\tool.exe"};
    CatalogApp extra{L"系统工具", L"system-setting:tool", {}, L"c:\\windows\\TOOL.EXE"};
    extra.searchOnly = true;
    extra.searchAliases = {L"管理工具"};
    std::vector<CatalogApp> apps{existing};
    MergeSystemSearchApps(apps, {extra});
    MergeSystemSearchApps(apps, {extra});
    Check(apps.size() == 2 && apps[0].id == existing.id && !apps[0].searchOnly && apps[0].searchAliases.size() == 2,
          "Repeated refresh preserves both stable IDs and enriches the ordinary app");
    Check(AppCatalog::Matches(apps[0], L"管理工具"), "Merged aliases participate in app searches");
    extra.id += L":other-page";
    extra.args = L"/different-page";
    MergeSystemSearchApps(apps, {extra});
    Check(apps.size() == 3, "Different setting IDs and command arguments remain distinct");
    struct Row {
        wchar_t letter;
        int folder;
        CatalogApp app;
    };
    struct Tile {
        bool folder;
        std::wstring name;
    };
    auto rows = BuildStartMenuAllAppsRows<Row>(std::vector<Tile>{}, apps, [](const auto&) { return false; });
    Check(std::ranges::count_if(rows, [](const Row& r) { return !r.letter; }) == 1, "Search-only settings stay out of All apps");
    rows = BuildStartMenuAllAppsRows<Row>(std::vector<Tile>{}, apps, [&](const auto& id) { return id == extra.id; });
    Check(std::ranges::any_of(rows, [](const Row& r) { return r.letter == kStartMenuHiddenHead; }), "Hidden settings remain recoverable");
}

void CheckExistingLaunches()
{
    CatalogApp shortcut{L"Profile", L"C:\\Apps\\Profile.lnk", {}, L"C:\\Apps\\browser.exe", L"--profile=one"};
    Check(CatalogLaunchRequest(shortcut).parameters.empty(), "Shortcut launch does not duplicate stored arguments");
    Check(CatalogLaunchRequest(shortcut).kind == LaunchTargetKind::Shortcut, "Shortcut stays a shortcut");
    shortcut.workDir = L"D:\\Project data";
    Check(CatalogLaunchRequest(shortcut).workingDirectory == shortcut.workDir, "Upstream shortcut Start-in directory is preserved");
    CatalogApp direct{L"Tool", L"C:\\Windows\\tool.exe", {}, L"C:\\Windows\\tool.exe", L"/page one"};
    Check(CatalogLaunchRequest(direct).parameters == direct.args, "Direct executable retains arguments");
    direct.workDir = L"D:\\Project data";
    Check(CatalogLaunchRequest(direct).workingDirectory == direct.workDir, "Direct executable preserves explicit working directory");
    CatalogApp packaged{L"App", L"Vendor.App!App"};
    Check(CatalogLaunchRequest(packaged).target == L"shell:AppsFolder\\Vendor.App!App", "Ordinary AppsFolder launch is preserved");
}

void CheckSearchScope()
{
    const auto primary = Parse(MainPageXml());
    CatalogApp toggle = primary[0];
    toggle.id = L"system-setting:AAA_SystemSettings_Device_BluetoothRadioToggle";
    Check(!IsPrimarySystemSearchApp(toggle), "A switch sharing a main page is not a separate search result");
    CatalogApp uncommon = primary[0];
    uncommon.id = L"system-setting:AAA_SettingsPagePrivacyCalendar";
    uncommon.args = L"page=SettingsPagePrivacyCalendar";
    Check(!IsPrimarySystemSearchApp(uncommon), "Specialist settings pages are omitted");
    CatalogApp troubleshooter{L"Bluetooth troubleshooting", L"system-setting:Classic_troubleshooter", {}, L"C:\\Windows\\System32\\msdt.exe"};
    troubleshooter.searchOnly = true;
    Check(!AppCatalog::Matches(troubleshooter, L"Bluetooth"), "Troubleshooting tasks are omitted even for a name match");
    CatalogApp duplicate = primary[0];
    duplicate.id += L"-2";
    duplicate.name = L"Another Bluetooth heading";
    CatalogApp legacy = primary[0];
    legacy.aumid.clear();
    legacy.args.clear();
    legacy.target = L"ms-settings:bluetooth";
    legacy.id = L"system-setting:AAA_SettingsPagePCSystemBluetooth";
    std::vector<CatalogApp> results{primary[0], duplicate, legacy};
    DeduplicateSystemSearchResults(results);
    Check(results.size() == 1 && results[0].id == primary[0].id, "Equivalent modern/legacy page results collapse without changing the preferred result");
    Check(CatalogLaunchRequest(toggle).parameters == primary[0].args, "An existing pin to a filtered item still has its launch target");
    Check(!AppCatalog::Matches(primary[0], L"AAA_SettingsPage"), "Internal setting IDs are not search keywords");
}
} // namespace

int main()
{
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    CheckParsingAndLaunch();
    CheckIndexFilteringAndFallback();
    CheckMergingAndAllApps();
    CheckExistingLaunches();
    CheckSearchScope();
    winrt::uninit_apartment();
    return g_failures ? 1 : 0;
}
