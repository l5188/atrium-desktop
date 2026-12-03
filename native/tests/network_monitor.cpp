#include "render/wifi_glyph.h"
#include "shell/network_monitor.h"
#include "shell/system_status.h"
#include "shell/wifi.h"
#include "ui/control_center.h"

#include <gtest/gtest.h>

#include <cstdint>

using namespace atrium;

namespace {

TEST(NetworkMonitorTest, LinkSpeedMbps)
{
    EXPECT_EQ(LinkSpeedMbps(0), 0.0) << "zero link speed stays zero";
    EXPECT_EQ(LinkSpeedMbps(1000000000ULL), 1000.0) << "1 Gbps reports 1000 Mbps";
    EXPECT_EQ(LinkSpeedMbps(2500000000ULL), 2500.0) << "2.5 Gbps reports 2500 Mbps";
    EXPECT_EQ(LinkSpeedMbps(~uint64_t{0}), 0.0) << "NDIS_LINK_SPEED_UNKNOWN reports zero instead of ~1.8e13 Mbps";
}

TEST(NetworkMonitorTest, MergeAndClassifyWifiNetworks)
{
    constexpr GUID kGuid1{0x11111111, 0, 0, {1}}, kGuid2{0x22222222, 0, 0, {2}};
    const auto m1 = MergeWifiNetworks({{L"HiddenNet", L"HiddenNet", 72, true, true, kGuid1}});
    ASSERT_EQ(m1.size(), 1u) << "hidden SSID via profile";
    EXPECT_EQ(m1[0].ssid, L"HiddenNet") << "hidden SSID via profile";
    EXPECT_TRUE(m1[0].connected) << "hidden SSID via profile";
    EXPECT_TRUE(IsEqualGUID(m1[0].interfaceGuid, kGuid1)) << "hidden SSID via profile";

    const auto m2 = MergeWifiNetworks({{L"Neighbor", L"", 95, true, false, kGuid1},
                                       {L"Office", L"Office", 55, true, true, kGuid1},
                                       {L"Cafe", L"Cafe", 40, false, false, kGuid2},
                                       {L"Home5G", L"Home5G", 80, true, true, kGuid2}});
    ASSERT_EQ(m2.size(), 4u) << "two connected interfaces and ordering";
    EXPECT_EQ(m2[0].ssid, L"Home5G") << "two connected interfaces and ordering";
    EXPECT_EQ(m2[1].ssid, L"Office") << "two connected interfaces and ordering";
    EXPECT_EQ(m2[2].ssid, L"Neighbor") << "two connected interfaces and ordering";
    EXPECT_EQ(m2[3].ssid, L"Cafe") << "two connected interfaces and ordering";
    EXPECT_TRUE(IsEqualGUID(m2[0].interfaceGuid, kGuid2)) << "two connected interfaces and ordering";
    EXPECT_TRUE(IsEqualGUID(m2[1].interfaceGuid, kGuid1)) << "two connected interfaces and ordering";

    const auto m3 = MergeWifiNetworks({{L"Corp", L"Corp-Old", 90, true, false, kGuid2}, {L"Corp", L"Corp-New", 65, true, true, kGuid1}});
    ASSERT_EQ(m3.size(), 1u) << "connected profile/interface wins and keeps max signal";
    EXPECT_TRUE(m3[0].connected) << "connected profile/interface wins and keeps max signal";
    EXPECT_EQ(m3[0].profile, L"Corp-New") << "connected profile/interface wins and keeps max signal";
    EXPECT_TRUE(IsEqualGUID(m3[0].interfaceGuid, kGuid1)) << "connected profile/interface wins and keeps max signal";
    EXPECT_EQ(m3[0].signal, 90) << "connected profile/interface wins and keeps max signal";

    EXPECT_EQ(ClassifyWifiListStatus(0, false, false), WifiListStatus::NoAdapter) << "status classification";
    EXPECT_EQ(ClassifyWifiListStatus(2, false, true), WifiListStatus::AccessDenied) << "status classification";
    EXPECT_EQ(ClassifyWifiListStatus(2, true, true), WifiListStatus::Ok) << "status classification";
    EXPECT_EQ(ClassifyWifiListStatus(1, false, false), WifiListStatus::Error) << "status classification";
    EXPECT_EQ(ClassifyWifiListStatus(0, false, false, ERROR_ACCESS_DENIED), WifiListStatus::AccessDenied) << "status classification";

    EXPECT_EQ(ResolveWifiSsid(L"Campus", true, L"Other"), L"Campus") << "hidden profile SSID fallback";
    EXPECT_EQ(ResolveWifiSsid(L"", true, L"HiddenCorp"), L"HiddenCorp") << "hidden profile SSID fallback";
    EXPECT_TRUE(ResolveWifiSsid(L"", false, L"HiddenCorp").empty()) << "hidden profile SSID fallback";
    EXPECT_TRUE(ResolveWifiSsid(L"", true, L"").empty()) << "hidden profile SSID fallback";
    EXPECT_TRUE(ResolveWifiSsid(L"", true, nullptr).empty()) << "hidden profile SSID fallback";

    const auto mergedHidden = MergeWifiNetworks({{L"", L"", 80, true, false, kGuid1},
                                                 {ResolveWifiSsid(L"", true, L"HiddenCorp"), L"HiddenCorp", 70, true, false, kGuid1},
                                                 {L"HiddenCorp", L"HiddenCorp", 85, true, true, kGuid2}});
    ASSERT_EQ(mergedHidden.size(), 1u) << "MergeWifiNetworks drops empty SSID and merges resolved hidden profile";
    EXPECT_EQ(mergedHidden[0].ssid, L"HiddenCorp") << "MergeWifiNetworks drops empty SSID and merges resolved hidden profile";
    EXPECT_TRUE(mergedHidden[0].connected) << "MergeWifiNetworks drops empty SSID and merges resolved hidden profile";
    EXPECT_EQ(mergedHidden[0].signal, 85) << "MergeWifiNetworks drops empty SSID and merges resolved hidden profile";

    const WifiListSummary connDenied = ClassifyWifiListRead(1, true, false, false, true);
    const WifiListSummary connListOk = ClassifyWifiListRead(2, true, true, false, true);
    const WifiListSummary disconnDenied = ClassifyWifiListRead(1, false, false, false, true);
    const WifiListSummary noAdapter = ClassifyWifiListRead(0, false, false, false, false);
    EXPECT_EQ(connDenied.status, WifiListStatus::Ok) << "ClassifyWifiListRead preserves listAccessDenied when connected";
    EXPECT_TRUE(connDenied.listAccessDenied) << "ClassifyWifiListRead preserves listAccessDenied when connected";
    EXPECT_EQ(connListOk.status, WifiListStatus::Ok) << "ClassifyWifiListRead preserves listAccessDenied when connected";
    EXPECT_FALSE(connListOk.listAccessDenied) << "ClassifyWifiListRead preserves listAccessDenied when connected";
    EXPECT_EQ(disconnDenied.status, WifiListStatus::AccessDenied) << "ClassifyWifiListRead preserves listAccessDenied when connected";
    EXPECT_TRUE(disconnDenied.listAccessDenied) << "ClassifyWifiListRead preserves listAccessDenied when connected";
    EXPECT_EQ(noAdapter.status, WifiListStatus::NoAdapter) << "ClassifyWifiListRead preserves listAccessDenied when connected";
    EXPECT_FALSE(noAdapter.listAccessDenied) << "ClassifyWifiListRead preserves listAccessDenied when connected";
}

TEST(NetworkMonitorTest, PrimaryLinkAndTooltips)
{
    using K = NetworkLink::Kind;
    EXPECT_EQ(PickPrimaryLink({}), -1) << "primary link selection and WifiSteps";
    EXPECT_EQ(PickPrimaryLink({{1, K::Ethernet, false, 10}, {2, K::Wifi, true, 50}}), 1) << "primary link selection and WifiSteps";
    EXPECT_EQ(PickPrimaryLink({{1, K::Wifi, true, 25}, {2, K::Ethernet, true, 35}}), 0) << "primary link selection and WifiSteps";
    EXPECT_EQ(PickPrimaryLink({{2, K::Wifi, true, 25}, {1, K::Ethernet, true, 25}}), 1) << "primary link selection and WifiSteps";
    EXPECT_EQ(WifiSteps(-1), 3) << "primary link selection and WifiSteps";
    EXPECT_EQ(WifiSteps(20), 1) << "primary link selection and WifiSteps";
    EXPECT_EQ(WifiSteps(40), 2) << "primary link selection and WifiSteps";
    EXPECT_EQ(WifiSteps(80), 3) << "primary link selection and WifiSteps";

    SystemStatus legacy, staleGlobal,
        both{.connected = true, .links = {{K::Ethernet, 1, L"Ethernet", L"CorpNet", true, true, -1}, {K::Wifi, 2, L"Wi-Fi", L"Home5G", true, false, 88}}},
        noPri{.links = {{K::Wifi, 2, L"Wi-Fi", L"Home5G", false, false, -1}, {K::Ethernet, 1, L"Ethernet", L"LAN", false, false, -1}}},
        single{.connected = true, .network = L"Home", .wifi = true, .signal = -1},
        wifiOnly{.connected = true, .wifi = true, .links = {{K::Wifi, 2, L"Wi-Fi", L"Home5G", true, true, 80}}},
        wiredOnly{.connected = true, .links = {{K::Ethernet, 1, L"Ethernet", L"Office", true, true, -1}}};
    DeriveNetworkStatus(legacy, true, true, L"Dialup", {true, true, L"Home", 75});
    DeriveNetworkStatus(staleGlobal, false, false, L"", {true, true, L"HiddenCorp", 64});
    DeriveNetworkStatus(both, false, true, L"", {});
    DeriveNetworkStatus(noPri, true, true, L"", {});

    EXPECT_TRUE(legacy.online) << "DeriveNetworkStatus";
    EXPECT_TRUE(legacy.connected) << "DeriveNetworkStatus";
    EXPECT_TRUE(legacy.wifi) << "DeriveNetworkStatus";
    EXPECT_EQ(legacy.signal, 75) << "DeriveNetworkStatus";
    EXPECT_EQ(legacy.network, L"Dialup") << "DeriveNetworkStatus";
    EXPECT_FALSE(staleGlobal.online) << "DeriveNetworkStatus";
    EXPECT_TRUE(staleGlobal.connected) << "DeriveNetworkStatus";
    EXPECT_TRUE(staleGlobal.wifi) << "DeriveNetworkStatus";
    EXPECT_EQ(staleGlobal.signal, 64) << "DeriveNetworkStatus";
    EXPECT_EQ(staleGlobal.network, L"HiddenCorp") << "DeriveNetworkStatus";
    EXPECT_TRUE(both.online) << "DeriveNetworkStatus";
    EXPECT_TRUE(both.connected) << "DeriveNetworkStatus";
    EXPECT_FALSE(both.wifi) << "DeriveNetworkStatus";
    EXPECT_EQ(both.network, L"CorpNet") << "DeriveNetworkStatus";
    EXPECT_EQ(both.signal, 0) << "DeriveNetworkStatus";
    EXPECT_TRUE(noPri.online) << "DeriveNetworkStatus";
    EXPECT_TRUE(noPri.connected) << "DeriveNetworkStatus";
    EXPECT_FALSE(noPri.wifi) << "DeriveNetworkStatus";
    EXPECT_EQ(noPri.network, L"LAN") << "DeriveNetworkStatus";

    EXPECT_EQ(FormatNetworkTooltip(single), L"Wi-Fi Home") << "single wifi unknown signal omits signal";
    SystemStatus airplaneOnly{.connected = false, .airplane = true};
    EXPECT_EQ(FormatNetworkTooltip(airplaneOnly), L"Airplane mode") << "disconnected airplane mode tooltip";
    single.links = {{K::Wifi, 2, L"Wi-Fi", L"", true, false, -1},
                    {K::Ethernet, 1, L"Ethernet", L"Office", true, true, -1},
                    {K::Other, 3, L"WWAN", L"5G", false, false, -1},
                    {K::Wifi, 4, L"Wi-Fi 2", L"Guest", false, false, 60}};
    EXPECT_EQ(FormatNetworkTooltip(single), L"Office\nWi-Fi Wi-Fi\n5G\n+1 more") << "tooltip and control centre subtitles";
    EXPECT_EQ(WifiTileSubtitle(both, true, true, true, false), L"Ethernet · Home5G") << "tooltip and control centre subtitles";
    EXPECT_EQ(WifiTileSubtitle(both, true, true, true, true), L"Ethernet · Connected") << "tooltip and control centre subtitles";
    EXPECT_EQ(WifiTileSubtitle(both, true, true, false, false), L"Off · Ethernet") << "tooltip and control centre subtitles";
    EXPECT_EQ(WifiTileSubtitle(wifiOnly, true, true, true, false), L"Home5G") << "tooltip and control centre subtitles";
    EXPECT_EQ(WifiTileSubtitle(wifiOnly, false, false, false, false), L"Home5G") << "tooltip and control centre subtitles";
    EXPECT_EQ(WifiTileSubtitle(wiredOnly, true, false, false, false), L"Ethernet") << "tooltip and control centre subtitles";
    EXPECT_EQ(WifiTileSubtitle(wiredOnly, true, true, true, false), L"Ethernet") << "tooltip and control centre subtitles";
}

} // namespace
