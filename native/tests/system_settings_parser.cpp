#include "shell/system_search.h"

#include <shlwapi.h>
#include <winrt/base.h>

#include <iostream>

using namespace atrium;
using namespace atrium::system_search_detail;

namespace {
int g_failures = 0;

void CheckDestination(const std::string& identity, const std::wstring& arguments, const char* message)
{
    const std::string xml = "<PCSettings><SearchableContent><Filename>ParserTest</Filename><SettingIdentity>" + identity +
                            "</SettingIdentity><SettingInformation><Description>Test settings</Description>"
                            "</SettingInformation></SearchableContent></PCSettings>";
    winrt::com_ptr<IStream> stream;
    stream.attach(SHCreateMemStream(reinterpret_cast<const BYTE*>(xml.data()), UINT(xml.size())));
    const auto apps = ReadSettingsXml(stream.get(), {}, L"C:\\Windows");
    if (apps.size() != 1 || apps.front().aumid != kSettingsApp || apps.front().args != arguments) {
        std::cerr << "FAIL: " << message << '\n';
        ++g_failures;
    }
}

void CheckNodePaths()
{
    CheckDestination(R"xml(<SettingPaths><Path>
        <Node Type="Page">SettingsPagePowerAndBattery</Node>
        <Node Type="Group">SettingsGroup_PowerAndBattery</Node>
        <Node Type="Group">BatterySaver_UsagePage_AppsBreakdown</Node>
        <Node Type="Setting">BatteryUsageDetails</Node>
        </Path></SettingPaths>)xml",
                     L"page=SettingsPagePowerAndBattery&target=BatterySaver_UsagePage_AppsBreakdown",
                     "Nested groups select the most specific group, not its parent or a Setting node");
    CheckDestination(R"xml(<SettingPaths><Path>
        <Node Type="PageGroup">UnrelatedPageGroup</Node>
        <Node Type="Page">SettingsPageAudio</Node>
        <Node Type="Setting">UnrelatedSetting</Node>
        <Node Type="FutureKind">UnrelatedFutureNode</Node>
        <Node>UntypedNode</Node>
        </Path></SettingPaths>)xml",
                     L"page=SettingsPageAudio", "Unsupported Node kinds do not become a target group");
    CheckDestination(R"xml(<SettingPaths>
        <Path><Node Type="Page">SettingsPageAudio</Node></Path>
        <Path><Node Type="Page">SettingsPageDevices</Node><Node Type="Group">DevicesGroup</Node></Path>
        </SettingPaths>)xml",
                     L"page=SettingsPageAudio", "A later path cannot add its group to the first page-only destination");
    CheckDestination(R"xml(<SettingPaths>
        <Path><Node Type="Group">OrphanGroup</Node></Path>
        <Path><Node Type="Page">SettingsPageAudio</Node><Node Type="Group">AudioGroup</Node></Path>
        <Path><Node Type="Page">SettingsPageDevices</Node><Node Type="Group">DevicesGroup</Node></Path>
        </SettingPaths>)xml",
                     L"page=SettingsPageAudio&target=AudioGroup", "Select the first path with a page and keep its group isolated");
    CheckDestination(R"xml(<SettingPaths><Path/>
        <Path><Node Type="Page">SettingsPageAudio</Node><Node Type="Group">AudioGroup</Node><Node Type="Group"/></Path>
        </SettingPaths>)xml",
                     L"page=SettingsPageAudio&target=AudioGroup", "Empty paths and groups do not erase a valid destination");
}

void CheckLegacyPaths()
{
    CheckDestination(R"xml(<SettingPaths><Path><PageID>SettingsPageAudio</PageID><GroupID>AudioGroup</GroupID></Path>
        <Path><PageID>SettingsPageDevices</PageID><GroupID>DevicesGroup</GroupID></Path></SettingPaths>)xml",
                     L"page=SettingsPageAudio&target=AudioGroup", "Legacy PageID and GroupID remain supported");
    CheckDestination(R"xml(<SettingPaths><Path><PageID>SettingsPageAudio</PageID></Path>
        <Path><PageID>SettingsPageDevices</PageID><GroupID>DevicesGroup</GroupID></Path></SettingPaths>)xml",
                     L"page=SettingsPageAudio", "Legacy alternatives cannot supply a group for another page");
    CheckDestination("<PageID>SettingsPageAudio</PageID><GroupID>AudioGroup</GroupID>", L"page=SettingsPageAudio&target=AudioGroup",
                     "Direct SettingIdentity fields remain supported without SettingPaths");
    CheckDestination(R"xml(<PageID>SettingsPageAudio</PageID><SettingPaths>
        <Path><GroupID>OrphanGroup</GroupID></Path></SettingPaths>)xml",
                     L"page=SettingsPageAudio", "An incomplete path cannot supply a group for the direct legacy page");
    CheckDestination(R"xml(<GroupID>OrphanGroup</GroupID><SettingPaths>
        <Path><PageID>SettingsPageAudio</PageID></Path></SettingPaths>)xml",
                     L"page=SettingsPageAudio", "Direct legacy groups cannot leak into a selected path");
}
} // namespace

int main()
{
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    CheckNodePaths();
    CheckLegacyPaths();
    winrt::uninit_apartment();
    return g_failures ? 1 : 0;
}
