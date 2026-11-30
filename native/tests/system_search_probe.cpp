// Read-only catalog probe. Only an explicit --launch <exact id> opens a result.
#include "shell/system_search.h"

#include <winrt/base.h>

#include <algorithm>
#include <iostream>

int wmain(int argc, wchar_t** argv)
{
    using namespace atrium;
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    const auto before = GetTickCount64();
    std::vector<CatalogApp> apps;
    MergeSystemSearchApps(apps, ReadSystemSearchApps());
    if (argc == 3 && std::wstring_view(argv[1]) == L"--launch") {
        const auto app = std::ranges::find_if(apps, [&](const auto& a) { return a.id == argv[2]; });
        if (app == apps.end())
            return 2;
        StartShellLaunch();
        const bool launched = AppCatalog::Launch(*app);
        StopShellLaunch();
        std::cout << "Launch accepted: " << launched << '\n';
        return launched ? 0 : 1;
    }
    const size_t retained = apps.size();
    std::erase_if(apps, [](const auto& app) { return !IsPrimarySystemSearchApp(app); });
    DeduplicateSystemSearchResults(apps);
    std::cout << "Searchable system entries: " << apps.size() << "; retained for existing pins: " << retained << "; load ms: " << GetTickCount64() - before
              << '\n';
    const auto searchStart = GetTickCount64();
    for (const auto* query : {L"注册表", L"环境变量", L"蓝牙",     L"代理", L"显示",     L"声音", L"卸载",    L"防火墙",    L"服务", L"设备管理",
                              L"磁盘",   L"任务计划", L"远程桌面", L"更新", L"屏幕键盘", L"鼠标", L"network", L"bluetooth", L"zcb",  L"hjbl"}) {
        std::vector<CatalogApp> matches;
        const auto prepared = AppCatalog::PrepareQuery(query);
        for (const auto& app : apps)
            if (AppCatalog::MatchesPrepared(app, prepared))
                matches.push_back(app);
        std::cout << winrt::to_string(query) << ": " << matches.size() << '\n';
        for (size_t i = 0; i < std::min<size_t>(matches.size(), 2); ++i) {
            const auto req = CatalogLaunchRequest(matches[i]);
            std::cout << "  " << winrt::to_string(matches[i].name) << " | " << winrt::to_string(matches[i].id) << " | " << winrt::to_string(req.target) << " | "
                      << winrt::to_string(req.parameters) << '\n';
        }
    }
    std::cout << "20 queries ms: " << GetTickCount64() - searchStart << '\n';
    winrt::uninit_apartment();
    return apps.empty() ? 1 : 0;
}
