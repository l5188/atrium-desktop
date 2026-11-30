#include "shell/system_search.h"

#include "log.h"
#include "shell/app_catalog_rules.h"

#include <shlwapi.h>
#include <xmllite.h>
#include <winrt/base.h>

#include <algorithm>
#include <filesystem>
#include <set>

namespace atrium::system_search_detail {
namespace {

struct Setting {
    std::wstring id, page, group, link, description;
};

struct SettingPath {
    std::wstring page, group;
};

std::wstring Localized(const std::wstring& resource)
{
    if (resource.empty() || resource.front() != L'@')
        return resource;
    wchar_t buffer[16384]{};
    if (SUCCEEDED(SHLoadIndirectString(resource.c_str(), buffer, DWORD(std::size(buffer)), nullptr)))
        return buffer;
    return {};
}

bool SetClassicTarget(CatalogApp& app, const std::wstring& link, const std::wstring& windowsDirectory)
{
    if (link.starts_with(L"Microsoft.")) {
        const size_t slash = link.find(L'\\');
        app.target = windowsDirectory + L"\\System32\\control.exe";
        app.args = L"/name " + link.substr(0, slash);
        if (slash != std::wstring::npos)
            app.args += L" /page " + link.substr(slash + 1);
        return true;
    }
    wchar_t expanded[32768]{};
    const DWORD count = ExpandEnvironmentStringsW(link.c_str(), expanded, DWORD(std::size(expanded)));
    if (!count || count > std::size(expanded))
        return false;
    const std::wstring command = expanded;
    size_t end = command.empty() ? 0 : command.front() == L'"' ? command.find(L'"', 1) : command.find_first_of(L" \t");
    if (end == std::wstring::npos)
        end = command.size();
    const bool quoted = !command.empty() && command.front() == L'"';
    app.target = command.substr(quoted ? 1 : 0, end - (quoted ? 1 : 0));
    if (!IsCatalogDrivePath(app.target) || !FoldCatalogText(app.target).ends_with(L".exe"))
        return false;
    const size_t args = command.find_first_not_of(L" \t", end + (quoted && end < command.size() ? 1 : 0));
    if (args != std::wstring::npos)
        app.args = command.substr(args);
    return GetFileAttributesW(app.target.c_str()) != INVALID_FILE_ATTRIBUTES;
}

CatalogApp MakeApp(const Setting& setting, const SettingNames& names, const std::wstring& windowsDirectory)
{
    CatalogApp app;
    const auto cached = names.entries.find(setting.id);
    if (setting.id.empty() || (names.available && cached == names.entries.end()))
        return app;
    app.name = cached != names.entries.end() && !cached->second.empty() ? cached->second.front() : Localized(setting.description);
    if (app.name.empty())
        return {};
    app.id = L"system-setting:" + setting.id;
    app.system = app.searchOnly = true;
    // Windows 11 still publishes this Windows 10 page ID in its active index,
    // but activation falls back to Home. The public URI works on both versions.
    if (setting.page == L"SettingsPagePCSystemBluetooth") {
        app.target = L"ms-settings:bluetooth";
    } else if (setting.page.starts_with(L"SettingsPage")) {
        app.aumid = kSettingsApp;
        app.args = L"page=" + setting.page;
        if (!setting.group.empty())
            app.args += L"&target=" + setting.group;
    } else if (!SetClassicTarget(app, setting.link, windowsDirectory)) {
        return {};
    }
    // Broad OS synonyms (for individual switches and help tasks) make simple queries noisy.
    if (const auto aliases = MainSettingsAliases(setting.page); !aliases.empty())
        app.searchAliases.push_back(aliases);
    if (FoldCatalogText(app.args) == L"sysdm.cpl,editenvironmentvariables")
        app.searchAliases = {L"Environment variables", L"环境变量"};
    if (FoldCatalogText(app.args).find(L"diskmgmt.msc") != std::wstring::npos)
        app.searchAliases.emplace_back(L"Disk management 磁盘管理");
    return app;
}

void SetField(Setting& setting, const std::wstring& field, const std::wstring& text)
{
    if (field == L"Filename")
        setting.id = text;
    else if (field == L"Description")
        setting.description = text;
    else if (field == L"DeepLink")
        setting.link = text;
}

void SetPathField(SettingPath& path, const std::wstring& field, const std::wstring& text)
{
    if (text.empty())
        return;
    if (field == L"PageID" && path.page.empty())
        path.page = text;
    else if (field == L"GroupNode" || (field == L"GroupID" && path.group.empty()))
        path.group = text;
}

struct SettingsXmlState {
    std::vector<CatalogApp> apps;
    std::set<std::wstring> ids;
    Setting setting;
    SettingPath path, directPath;
    bool inIdentity = false, inPath = false, selectedPath = false;
    std::wstring field, text;
};

void BeginSettingsElement(IXmlReader* reader, SettingsXmlState& state)
{
    const wchar_t* name = nullptr;
    reader->GetLocalName(&name, nullptr);
    state.field = name ? name : L"";
    state.text.clear();
    if (state.field == L"SearchableContent") {
        state.setting = {};
        state.path = state.directPath = {};
        state.inIdentity = state.inPath = state.selectedPath = false;
    } else if (state.field == L"SettingIdentity") {
        state.inIdentity = !reader->IsEmptyElement();
    } else if (state.field == L"Path" && state.inIdentity) {
        state.path = {};
        state.inPath = !reader->IsEmptyElement();
    } else if (state.field == L"Node") {
        state.field.clear();
        if (SUCCEEDED(reader->MoveToAttributeByName(L"Type", nullptr))) {
            const wchar_t* nodeType = nullptr;
            reader->GetValue(&nodeType, nullptr);
            if (nodeType && wcscmp(nodeType, L"Page") == 0)
                state.field = L"PageID";
            else if (nodeType && wcscmp(nodeType, L"Group") == 0)
                state.field = L"GroupNode";
            reader->MoveToElement();
        }
    }
}

bool AppendSettingsText(IXmlReader* reader, SettingsXmlState& state)
{
    UINT length = 0;
    const wchar_t* value = nullptr;
    reader->GetValue(&value, &length);
    if (length > 32768 || state.text.size() + length > 32768)
        return false;
    if (value)
        state.text.append(value, length);
    return true;
}

bool EndSettingsElement(IXmlReader* reader, SettingsXmlState& state, const SettingNames& names, const std::wstring& windowsDirectory)
{
    const wchar_t* name = nullptr;
    reader->GetLocalName(&name, nullptr);
    SetField(state.setting, state.field, state.text);
    if (state.inIdentity)
        SetPathField(state.inPath ? state.path : state.directPath, state.field, state.text);
    state.field.clear();
    state.text.clear();
    if (name && wcscmp(name, L"Path") == 0 && state.inPath) {
        // A path is one destination. Later alternatives must not fill in a
        // missing group on the selected page; nested Group nodes end at
        // the most specific target within this path.
        if (!state.selectedPath && !state.path.page.empty()) {
            state.setting.page = state.path.page;
            state.setting.group = state.path.group;
            state.selectedPath = true;
        }
        state.inPath = false;
    } else if (name && wcscmp(name, L"SettingIdentity") == 0) {
        if (!state.selectedPath) {
            state.setting.page = state.directPath.page;
            state.setting.group = state.directPath.group;
        }
        state.inIdentity = false;
    }
    if (name && wcscmp(name, L"SearchableContent") == 0) {
        auto app = MakeApp(state.setting, names, windowsDirectory);
        if (!app.id.empty() && state.ids.insert(app.id).second)
            state.apps.push_back(std::move(app));
    }
    return state.apps.size() <= 10000;
}

} // namespace

std::vector<CatalogApp> ReadSettingsXml(IStream* stream, const SettingNames& names, const std::wstring& windowsDirectory)
{
    winrt::com_ptr<IXmlReader> reader;
    if (!stream || FAILED(CreateXmlReader(__uuidof(IXmlReader), reader.put_void(), nullptr)))
        return {};
    reader->SetProperty(XmlReaderProperty_DtdProcessing, DtdProcessing_Prohibit);
    reader->SetProperty(XmlReaderProperty_MaxElementDepth, 32);
    if (FAILED(reader->SetInput(stream)))
        return {};
    SettingsXmlState state;
    XmlNodeType type;
    HRESULT result;
    while ((result = reader->Read(&type)) == S_OK) {
        switch (type) {
        case XmlNodeType_Element: BeginSettingsElement(reader.get(), state); break;
        case XmlNodeType_Text:
        case XmlNodeType_CDATA:
            if (!AppendSettingsText(reader.get(), state))
                return {};
            break;
        case XmlNodeType_EndElement:
            if (!EndSettingsElement(reader.get(), state, names, windowsDirectory))
                return {};
            break;
        default: break;
        }
    }
    return FAILED(result) ? std::vector<CatalogApp>{} : std::move(state.apps);
}

std::vector<CatalogApp> ReadWindowsSettings()
{
    wchar_t directory[MAX_PATH]{};
    const UINT length = GetWindowsDirectoryW(directory, MAX_PATH);
    if (!length || length >= MAX_PATH)
        return {};
    const std::wstring windowsDirectory(directory, length);
    const auto names = ReadSettingNames();
    std::vector<std::filesystem::path> files;
    std::error_code error;
    const auto folder = std::filesystem::path(windowsDirectory) / L"ImmersiveControlPanel" / L"Settings";
    for (std::filesystem::directory_iterator it(folder, error), end; !error && it != end; it.increment(error))
        if (it->path().filename().wstring().starts_with(L"AllSystemSettings_") && it->path().extension() == L".xml")
            files.push_back(it->path());
    // Prefer the PageID/GroupID format; newer installations also ship Node-based variants.
    std::ranges::sort(files, std::greater<>{});
    for (const auto& file : files) {
        winrt::com_ptr<IStream> stream;
        if (FAILED(SHCreateStreamOnFileEx(file.c_str(), STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL, FALSE, nullptr, stream.put())))
            continue;
        auto apps = ReadSettingsXml(stream.get(), names, windowsDirectory);
        if (!apps.empty()) {
            Log(L"catalog: read %zu settings (%zu active index entries) from %s", apps.size(), names.entries.size(), file.c_str());
            return apps;
        }
    }
    return {};
}

} // namespace atrium::system_search_detail
