#include "render/ui_font.h"

#include "log.h"
#include "win32_path.h"

#include <windows.h>

#include <winrt/base.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <vector>

namespace atrium {

namespace {

struct Face {
    winrt::com_ptr<IDWriteFontCollection> collection; // null: the system's fonts
    winrt::com_ptr<IDWriteTypography> tabular;
};

struct FormatEntry {
    winrt::com_ptr<IDWriteFactory> factory;
    int px8 = 0;
    DWRITE_FONT_WEIGHT weight = DWRITE_FONT_WEIGHT_NORMAL;
    winrt::com_ptr<IDWriteTextFormat> format;
    uint64_t lastUsed = 0;
};

struct LayoutEntry {
    winrt::com_ptr<IDWriteFactory> factory;
    winrt::com_ptr<IDWriteTextFormat> format;
    std::wstring text;
    int64_t widthQ = 0;
    int64_t heightQ = 0;
    winrt::com_ptr<IDWriteTextLayout> layout;
    size_t bytes = 0;
    uint64_t lastUsed = 0;
};

struct TextCache {
    std::vector<FormatEntry> formats;
    std::vector<LayoutEntry> layouts;
    size_t layoutBytes = 0;
    uint64_t stamp = 0;
};

TextCache& ThreadTextCache()
{
    thread_local TextCache cache;
    return cache;
}

} // namespace

const wchar_t* IconFontFamily()
{
    static const wchar_t* family = [] {
        winrt::com_ptr<IDWriteFactory> dw;
        winrt::com_ptr<IDWriteFontCollection> fonts;
        UINT32 index = 0;
        BOOL exists = FALSE;
        if (SUCCEEDED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(dw.put()))) &&
            SUCCEEDED(dw->GetSystemFontCollection(fonts.put())) && SUCCEEDED(fonts->FindFamilyName(L"Segoe Fluent Icons", &index, &exists)) && exists)
            return L"Segoe Fluent Icons";
        Log(L"font: no Segoe Fluent Icons, icons in Segoe MDL2 Assets");
        return L"Segoe MDL2 Assets";
    }();
    return family;
}

namespace {

const Face& TheFace()
{
    static Face face;
    static std::once_flag once;
    std::call_once(once, [] {
        wchar_t exe[MAX_PATH * 2] = {};
        GetModuleFileNameW(nullptr, exe, DWORD(std::size(exe)));
        std::wstring base = exe;
        base = base.substr(0, base.find_last_of(L'\\') + 1);
        // The package keeps one copy, with the settings app; a development build has its own.
        std::wstring dir;
        for (const wchar_t* sub : {L"Settings\\Fonts\\", L"Fonts\\"})
            if (GetFileAttributesW((base + sub + L"MiSans-Medium.otf").c_str()) != INVALID_FILE_ATTRIBUTES) {
                dir = base + sub;
                break;
            }
        if (dir.empty()) {
            Log(L"font: no MiSans next to the core, using Segoe UI");
            return;
        }
        winrt::com_ptr<IDWriteFactory5> dw;
        winrt::com_ptr<IDWriteFontSetBuilder1> builder;
        if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory5), reinterpret_cast<IUnknown**>(dw.put()))) ||
            FAILED(dw->CreateFontSetBuilder(builder.put())))
            return;
        for (const wchar_t* name : {L"MiSans-Medium.otf", L"MiSans-Demibold.otf", L"MiSans-Semibold.otf"}) {
            winrt::com_ptr<IDWriteFontFile> file;
            if (FAILED(dw->CreateFontFileReference((dir + name).c_str(), nullptr, file.put())) || FAILED(builder->AddFontFile(file.get()))) {
                Log(L"font: %s unreadable in %s, using Segoe UI", name, dir.c_str());
                return;
            }
        }
        winrt::com_ptr<IDWriteFontSet> set;
        winrt::com_ptr<IDWriteFontCollection1> collection;
        if (FAILED(builder->CreateFontSet(set.put())) || FAILED(dw->CreateFontCollectionFromFontSet(set.get(), collection.put())))
            return;
        UINT32 index = 0;
        BOOL exists = FALSE;
        collection->FindFamilyName(L"MiSans", &index, &exists);
        if (!exists)
            return;
        winrt::com_ptr<IDWriteTypography> tabular;
        if (SUCCEEDED(dw->CreateTypography(tabular.put())))
            tabular->AddFontFeature({DWRITE_FONT_FEATURE_TAG_TABULAR_FIGURES, 1});
        face.collection = collection;
        face.tabular = tabular;
        Log(L"font: MiSans");
    });
    return face;
}

} // namespace

HRESULT UiTextFormat(IDWriteFactory* dw, float px, DWRITE_FONT_WEIGHT weight, IDWriteTextFormat** out)
{
    const Face& face = TheFace();
    if (!face.collection)
        return dw->CreateTextFormat(L"Segoe UI Variable Text", nullptr, weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, px, L"", out);
    DWRITE_FONT_WEIGHT w = weight <= DWRITE_FONT_WEIGHT_NORMAL ? DWRITE_FONT_WEIGHT(380) :
                           weight <= DWRITE_FONT_WEIGHT_MEDIUM ? DWRITE_FONT_WEIGHT(450) :
                                                                 DWRITE_FONT_WEIGHT(520);
    return dw->CreateTextFormat(L"MiSans", face.collection.get(), w, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, px, L"zh-cn", out);
}

namespace {

HRESULT BuildTextLayout(IDWriteFactory* dw, const std::wstring& rendered, IDWriteTextFormat* f, float width, float height, IDWriteTextLayout** out)
{
    HRESULT hr = dw->CreateTextLayout(rendered.c_str(), UINT32(rendered.size()), f, width, height, out);
    if (SUCCEEDED(hr) && TheFace().tabular)
        (*out)->SetTypography(TheFace().tabular.get(), {0, UINT32(rendered.size())});
    return hr;
}

HRESULT CachedTextLayout(IDWriteFactory* dw, const std::wstring& rendered, IDWriteTextFormat* f, float width, float height, IDWriteTextLayout** out)
{
    if (!dw || !f || !out)
        return E_INVALIDARG;
    constexpr size_t kMaxTextLen = 256, kMaxLayouts = 192, kMaxLayoutBytes = 256 * 1024;
    if (rendered.size() > kMaxTextLen || !std::isfinite(width) || !std::isfinite(height))
        return BuildTextLayout(dw, rendered, f, width, height, out);
    const int64_t widthQ = std::llround(double(width) * 4.0);
    const int64_t heightQ = std::llround(double(height) * 4.0);
    TextCache& cache = ThreadTextCache();
    for (auto& e : cache.layouts) {
        if (e.factory.get() == dw && e.format.get() == f && e.widthQ == widthQ && e.heightQ == heightQ && e.text == rendered) {
            e.lastUsed = ++cache.stamp;
            e.layout.copy_to(out);
            return S_OK;
        }
    }
    winrt::com_ptr<IDWriteTextLayout> layout;
    const HRESULT hr = BuildTextLayout(dw, rendered, f, float(widthQ) / 4.f, float(heightQ) / 4.f, layout.put());
    if (FAILED(hr))
        return hr;
    const size_t entryBytes = 512 + rendered.size() * sizeof(wchar_t);
    while (!cache.layouts.empty() && (cache.layouts.size() >= kMaxLayouts || cache.layoutBytes + entryBytes > kMaxLayoutBytes)) {
        auto victim = std::ranges::min_element(cache.layouts, [](const LayoutEntry& a, const LayoutEntry& b) { return a.lastUsed < b.lastUsed; });
        cache.layoutBytes -= victim->bytes;
        cache.layouts.erase(victim);
    }
    LayoutEntry entry;
    entry.factory.copy_from(dw);
    entry.format.copy_from(f);
    entry.text = rendered;
    entry.widthQ = widthQ;
    entry.heightQ = heightQ;
    entry.layout = layout;
    entry.bytes = entryBytes;
    entry.lastUsed = ++cache.stamp;
    cache.layoutBytes += entryBytes;
    cache.layouts.push_back(std::move(entry));
    layout.copy_to(out);
    return S_OK;
}

IDWriteTextFormat* CachedMeasureFormat(IDWriteFactory* dw, float px, DWRITE_FONT_WEIGHT weight)
{
    if (!dw || !std::isfinite(px))
        return nullptr;
    constexpr size_t kMaxFormats = 32;
    const int px8 = int(std::lround(px * 8.f));
    TextCache& cache = ThreadTextCache();
    for (auto& e : cache.formats) {
        if (e.factory.get() == dw && e.px8 == px8 && e.weight == weight) {
            e.lastUsed = ++cache.stamp;
            return e.format.get();
        }
    }
    winrt::com_ptr<IDWriteTextFormat> fmt;
    if (FAILED(UiTextFormat(dw, float(px8) / 8.f, weight, fmt.put())))
        return nullptr;
    FormatEntry entry;
    entry.factory.copy_from(dw);
    entry.px8 = px8;
    entry.weight = weight;
    entry.format = fmt;
    entry.lastUsed = ++cache.stamp;
    if (cache.formats.size() >= kMaxFormats) {
        auto victim = std::ranges::min_element(cache.formats, [](const FormatEntry& a, const FormatEntry& b) { return a.lastUsed < b.lastUsed; });
        *victim = std::move(entry);
        return victim->format.get();
    }
    cache.formats.push_back(std::move(entry));
    return cache.formats.back().format.get();
}

} // namespace

HRESULT UiTextLayout(IDWriteFactory* dw, const std::wstring& s, IDWriteTextFormat* f, float width, float height, IDWriteTextLayout** out)
{
    const bool hasIsolate = TheFace().collection && std::ranges::any_of(s, [](wchar_t ch) { return ch >= 0x2060 && ch <= 0x2069; });
    const std::wstring stripped = hasIsolate ? StripInvisibleUiChars(s) : std::wstring{};
    const std::wstring& rendered = hasIsolate ? stripped : s;
    return CachedTextLayout(dw, rendered, f, width, height, out);
}

float MeasureUiText(IDWriteFactory* dw, const std::wstring& s, float px, DWRITE_FONT_WEIGHT weight)
{
    IDWriteTextFormat* f = CachedMeasureFormat(dw, px, weight);
    winrt::com_ptr<IDWriteTextLayout> layout;
    if (!f || FAILED(UiTextLayout(dw, s, f, 100000, 1000, layout.put())))
        return px * float(s.size()) * 0.6f;
    DWRITE_TEXT_METRICS m{};
    layout->GetMetrics(&m);
    return m.widthIncludingTrailingWhitespace;
}

void DrawUiText(ID2D1RenderTarget* rt, IDWriteFactory* dw, const std::wstring& s, IDWriteTextFormat* f, D2D1_RECT_F r, ID2D1Brush* b,
                D2D1_DRAW_TEXT_OPTIONS options)
{
    const bool hasIsolate = TheFace().collection && std::ranges::any_of(s, [](wchar_t ch) { return ch >= 0x2060 && ch <= 0x2069; });
    const std::wstring stripped = hasIsolate ? StripInvisibleUiChars(s) : std::wstring{};
    const std::wstring& rendered = hasIsolate ? stripped : s;
    bool digits = std::ranges::any_of(rendered, [](wchar_t c) { return c >= L'0' && c <= L'9'; });
    winrt::com_ptr<IDWriteTextLayout> layout;
    if (!digits || !TheFace().tabular || FAILED(CachedTextLayout(dw, rendered, f, r.right - r.left, r.bottom - r.top, layout.put()))) {
        rt->DrawText(rendered.c_str(), UINT32(rendered.size()), f, r, b, options);
        return;
    }
    const bool clip = (options & D2D1_DRAW_TEXT_OPTIONS_CLIP) != 0;
    if (clip)
        rt->PushAxisAlignedClip(r, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    rt->DrawTextLayout(D2D1::Point2F(r.left, r.top), layout.get(), b, options);
    if (clip)
        rt->PopAxisAlignedClip();
}

} // namespace atrium
