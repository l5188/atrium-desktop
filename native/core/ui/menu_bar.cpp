#include "ui/menu_bar.h"

#include "localization.h"
#include "log.h"
#include "posted.h"
#include "render/ui_font.h"
#include "render/wifi_glyph.h"
#include "shell/displays.h"
#include "shell/radios.h"
#include "shell/shell_icon.h"
#include "shell/shell_taskbar.h"
#include "shell/tray_model.h"
#include "ui/popup_theme.h"
#include "ui/widget_faces.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>

namespace atrium {

namespace {

// macOS's menu bar: 24 high, 13 text, titles 9 apart from their highlight's edge. Its symbols share one
// visual size (about the text's): kGlyphPx for font symbols, the Wi-Fi fan kFanR high, the battery
// kBatteryW wide; the kept apps' icons kAppPx, clear of the screen's edge.
constexpr float kHeight = 24, kTextPx = 13, kTitlePad = 9, kEdge = 10, kSlotW = 30, kPlateInset = 2.5f, kPlateR = 5;
constexpr float kGlyphPx = 14, kFanR = 10, kBatteryW = 24, kPercentPx = 12, kAppPx = 14;
constexpr UINT_PTR kClockTimer = 0x4D31;
constexpr DWORD kRadioEveryMs = 20000; // Bluetooth turned on or off elsewhere shows within this

MenuBar* g_menuBar = nullptr; // the WinEvent callback's

UINT AppBarNotice()
{
    static const UINT kNotice = RegisterWindowMessageW(L"Atrium.MenuBar.AppBar");
    return kNotice;
}

UINT WeatherNotice()
{
    static const UINT kNotice = RegisterWindowMessageW(L"Atrium.MenuBar.Weather");
    return kNotice;
}

UINT IconsNotice() // wParam: iconGen_ they were read for, lParam: std::vector<IconImage>* (taken)
{
    static const UINT kNotice = RegisterWindowMessageW(L"Atrium.MenuBar.Icons");
    return kNotice;
}

UINT RadioNotice() // wParam: a Bluetooth radio is there, lParam: it is on
{
    static const UINT kNotice = RegisterWindowMessageW(L"Atrium.MenuBar.Radios");
    return kNotice;
}

// Windows' taskbar and Start in light mode (Settings > Personalization > Colors), as the system style follows.
bool SystemUsesLight()
{
    DWORD v = 1, size = sizeof(v);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"SystemUsesLightTheme", RRF_RT_REG_DWORD, nullptr,
                 &v, &size);
    return v != 0;
}

// SetWindowCompositionAttribute's accent (user32, no header): the acrylic blur behind the window.
struct AccentPolicy {
    int state;
    int flags;
    DWORD color; // AABBGGRR
    int animation;
};
struct CompositionData {
    DWORD attribute;
    PVOID data;
    SIZE_T size;
};
constexpr DWORD kAccentPolicy = 19;
constexpr int kAccentDisabled = 0, kAccentAcrylic = 4;

void SetAccent(HWND hwnd, int state, DWORD color)
{
    using Fn = BOOL(WINAPI*)(HWND, CompositionData*);
    static auto fn = reinterpret_cast<Fn>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetWindowCompositionAttribute"));
    if (!fn)
        return;
    AccentPolicy accent{state, 2, color, 0};
    CompositionData data{kAccentPolicy, &accent, sizeof(accent)};
    fn(hwnd, &data);
}

D2D1_COLOR_F Rgba(uint32_t rgb, float a) { return D2D1::ColorF(rgb, a); }

std::wstring Degrees(float t) { return std::to_wstring(int(std::lround(t))) + L"°"; }

std::wstring Percent(const SystemStatus& s) { return s.batteryPercent < 0 ? std::wstring() : std::to_wstring(s.batteryPercent) + L"%"; }

} // namespace

MenuBar::MenuBar(HINSTANCE instance) : surface_(instance, L"Atrium Menu Bar", false, 0)
{
    g_menuBar = this;
    DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(dwrite_.put()));
    surface_.SetGlassless(true);
    surface_.SetRadius(0);
    surface_.paint = [this](Canvas& c) { Paint(c); };
    surface_.message = [this](UINT m, WPARAM w, LPARAM l, LRESULT& r) { return Message(m, w, l, r); };
}

MenuBar::~MenuBar()
{
    StopRadios();
    if (iconThread_.joinable())
        iconThread_.join();
    weatherSource_.reset();
    if (hook_)
        UnhookWinEvent(hook_);
    UpdateAppBar(false);
    if (g_menuBar == this)
        g_menuBar = nullptr;
}

void MenuBar::Apply(bool on, MenuBarStyle style, const std::vector<std::wstring>& items, const std::vector<PinnedApp>& apps)
{
    const bool appsChanged = apps != apps_;
    const bool changed = style != style_ || items != shownItems_ || appsChanged;
    style_ = style;
    if (style_ == MenuBarStyle::System)
        systemLight_ = SystemUsesLight();
    shownItems_ = items;
    if (appsChanged) {
        apps_ = apps;
        appIds_.clear();
        for (const PinnedApp& app : apps_)
            appIds_.push_back(appIdentity ? appIdentity(app) : std::pair<std::wstring, std::wstring>{});
        appIcons_.assign(apps_.size(), IconImage{});
        ++iconGen_;
        LoadAppIcons();
    }
    if (on == on_) {
        if (on && changed) {
            UpdateSources();
            ApplyBackdrop();
            Layout();
            surface_.Invalidate();
        }
        return;
    }
    on_ = on;
    if (on) {
        // A full-screen app coming to the front: the bar steps aside (UpdateShown).
        hook_ = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, &MenuBar::ForegroundEvent, 0, 0, WINEVENT_OUTOFCONTEXT);
        clock_ = Clock();
        UpdateSources();
        Place();
        SetTimer(surface_.Hwnd(), kClockTimer, 1000, nullptr);
        Log(L"menubar: on (%s%s)", style_ == MenuBarStyle::System ? L"system, " : L"",
            Look() == MenuBarStyle::Dark        ? L"dark" :
            Look() == MenuBarStyle::Transparent ? L"transparent" :
                                                  L"light");
        return;
    }
    if (hook_)
        UnhookWinEvent(hook_), hook_ = nullptr;
    KillTimer(surface_.Hwnd(), kClockTimer);
    UpdateSources();
    UpdateAppBar(false);
    surface_.Hide(false);
    shown_ = false;
    Log(L"menubar: off");
}

bool MenuBar::Shows(const wchar_t* id) const { return std::ranges::find(shownItems_, id) != shownItems_.end(); }

// The forecast is fetched, and the radios read, only while the bar shows their entries.
void MenuBar::UpdateSources()
{
    const bool weather = on_ && Shows(L"weather");
    if (weather && !weatherSource_) {
        weatherSource_ = std::make_unique<WeatherSource>(surface_.Hwnd(), WeatherNotice());
        weather_ = weatherSource_->Latest(); // the last one kept, until the first fetch
        weatherSource_->SetActive(true);
    } else if (!weather && weatherSource_) {
        weatherSource_.reset();
    }
    const bool radios = on_ && Shows(L"bluetooth");
    if (radios && !radioThread_.joinable()) {
        radioQuit_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        radioThread_ = std::thread([hwnd = surface_.Hwnd(), quit = radioQuit_] {
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
            do {
                const RadioState r = QueryRadios();
                PostMessageW(hwnd, RadioNotice(), r.btPresent, r.btOn);
            } while (WaitForSingleObject(quit, kRadioEveryMs) == WAIT_TIMEOUT);
            winrt::uninit_apartment();
        });
    } else if (!radios) {
        StopRadios();
    }
}

// Read off the UI thread (the shell blocks), at the size the bar shows them on its display.
void MenuBar::LoadAppIcons()
{
    if (apps_.empty())
        return;
    if (iconThread_.joinable())
        iconThread_.join();
    std::vector<std::wstring> names;
    names.reserve(apps_.size());
    for (const PinnedApp& app : apps_)
        names.push_back(!app.path.empty() ? app.path : L"shell:AppsFolder\\" + app.aumid);
    const int px = std::max(16, int(std::lround(16 * PopupScale(rect_.right > rect_.left ? rect_ : RECT{0, 0, 1, 1}))));
    iconThread_ = std::thread([hwnd = surface_.Hwnd(), gen = iconGen_, names = std::move(names), px] {
        winrt::init_apartment(winrt::apartment_type::single_threaded);
        auto icons = std::make_unique<std::vector<IconImage>>(names.size());
        for (size_t i = 0; i < names.size(); ++i)
            LoadShellImage(names[i], px, (*icons)[i]);
        PostOwned(hwnd, IconsNotice(), gen, std::move(icons)); // the bar has them now
        winrt::uninit_apartment();
    });
}

void MenuBar::StopRadios()
{
    if (!radioThread_.joinable())
        return;
    SetEvent(radioQuit_);
    radioThread_.join();
    CloseHandle(radioQuit_);
    radioQuit_ = nullptr;
}

void MenuBar::RefreshDisplays()
{
    if (on_)
        Place();
}

void MenuBar::SetStatus(const SystemStatus& status)
{
    if (status == status_)
        return;
    status_ = status;
    if (on_) {
        Layout();
        surface_.Invalidate();
    }
}

void MenuBar::SetIme(const std::wstring& glyph)
{
    if (glyph == ime_)
        return;
    ime_ = glyph;
    if (on_) {
        Layout();
        surface_.Invalidate();
    }
}

RECT MenuBar::EntryRect(const std::wstring& key) const
{
    for (const Item& it : items_)
        if (it.key == key)
            return RECT{rect_.left + LONG(std::lround(it.left * scale_)), rect_.top, rect_.left + LONG(std::lround(it.right * scale_)), rect_.bottom};
    return RECT{};
}

void CALLBACK MenuBar::ForegroundEvent(HWINEVENTHOOK, DWORD, HWND, LONG idObject, LONG, DWORD, DWORD)
{
    if (g_menuBar && idObject == OBJID_WINDOW && g_menuBar->on_)
        g_menuBar->UpdateShown();
}

void MenuBar::Place()
{
    HMONITOR monitor = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{sizeof(mi)};
    if (!GetMonitorInfoW(monitor, &mi))
        return;
    monitor_ = monitor;
    scale_ = PopupScale(mi.rcMonitor);
    rect_ = RECT{mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right, mi.rcMonitor.top + LONG(std::lround(kHeight * scale_))};
    UpdateAppBar(true);
    Layout();
    shown_ = false; // placed anew: UpdateShown shows it there
    UpdateShown();
}

void MenuBar::UpdateShown()
{
    const bool want = on_ && monitor_ && !(fullScreen_ && FullScreenInFront(monitor_));
    if (want == shown_ && (!want || surface_.Visible()))
        return;
    shown_ = want;
    if (!want) {
        surface_.Hide(false);
        Log(L"menubar: steps aside (a full-screen app)");
        return;
    }
    if (surface_.Visible())
        surface_.Move(rect_);
    else
        surface_.Show(rect_, false, POINT{(rect_.left + rect_.right) / 2, rect_.top}, false);
    ApplyBackdrop();
    surface_.Invalidate();
}

// The strip at the top of the screen is the bar's: maximized windows end below it.
void MenuBar::UpdateAppBar(bool on)
{
    APPBARDATA abd{sizeof(abd)};
    abd.hWnd = surface_.Hwnd();
    UINT_PTR out = 0;
    if (!on) {
        if (appBar_)
            TryAppBarMessage(ABM_REMOVE, abd, out);
        appBar_ = false;
        return;
    }
    if (!appBar_) {
        abd.uCallbackMessage = AppBarNotice();
        if (!TryAppBarMessage(ABM_NEW, abd, out) || !out)
            return;
        appBar_ = true;
    }
    const LONG h = rect_.bottom - rect_.top;
    abd.uEdge = ABE_TOP;
    abd.rc = rect_;
    if (!TryAppBarMessage(ABM_QUERYPOS, abd, out))
        return;
    abd.rc.bottom = abd.rc.top + h;
    if (!TryAppBarMessage(ABM_SETPOS, abd, out))
        return;
    if (!EqualRect(&abd.rc, &rect_))
        Log(L"menubar: app bar granted (%ld,%ld,%ld,%ld), wanted (%ld,%ld,%ld,%ld)", abd.rc.left, abd.rc.top, abd.rc.right, abd.rc.bottom, rect_.left,
            rect_.top, rect_.right, rect_.bottom);
}

// Light and dark: the system's acrylic, tinted as macOS's bar; transparent: nothing behind the ink, but
// an invisible piece of the bar's glass, through which its render thread measures what is behind it
// region by region (WM_GLASS_INK), as for the popups: the ink follows it.
void MenuBar::ApplyBackdrop()
{
    const MenuBarStyle look = Look();
    const bool transparent = look == MenuBarStyle::Transparent;
    surface_.SetGlassless(!transparent);
    if (transparent) {
        ShapeDip measure{D2D1::RectF(0, 0, float(rect_.right - rect_.left) / scale_, kHeight), 0};
        measure.fade = 1;
        surface_.SetShapes({measure});
    }
    switch (look) {
    case MenuBarStyle::Light:
    case MenuBarStyle::System: SetAccent(surface_.Hwnd(), kAccentAcrylic, 0x80F0F0F0); break;
    case MenuBarStyle::Dark: SetAccent(surface_.Hwnd(), kAccentAcrylic, 0x70201E1E); break;
    case MenuBarStyle::Transparent: SetAccent(surface_.Hwnd(), kAccentDisabled, 0); break;
    }
}

float MenuBar::TextWidth(const std::wstring& s, bool bold) const
{
    if (!dwrite_ || s.empty())
        return 0;
    return MeasureUiText(dwrite_.get(), s, kTextPx * scale_, bold ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL) / scale_;
}

std::wstring MenuBar::Clock() const
{
    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t date[64]{}, time[32]{};
    if (LanguageIsEnglish()) {
        GetDateFormatEx(L"en-US", 0, &st, L"ddd MMM d", date, int(std::size(date)), nullptr);
        GetTimeFormatEx(L"en-US", TIME_NOSECONDS, &st, nullptr, time, int(std::size(time)));
    } else {
        GetDateFormatEx(L"zh-CN", 0, &st, L"M月d日 ddd", date, int(std::size(date)), nullptr);
        GetTimeFormatEx(L"zh-CN", 0, &st, L"HH:mm", time, int(std::size(time)));
    }
    return std::wstring(date) + L"  " + time;
}

// The titles from the left, the entries from the right (DIP).
void MenuBar::Layout()
{
    items_.clear();
    const float w = float(rect_.right - rect_.left) / scale_;
    float x = kEdge;
    auto title = [&](const wchar_t* id, const std::wstring& text, bool bold) {
        if (!Shows(id))
            return;
        const float tw = std::ceil(TextWidth(text, bold)) + 2 * kTitlePad;
        items_.push_back({std::wstring(L"#") + id, x, x + tw});
        x += tw;
    };
    title(L"atrium", L"Atrium", true);
    title(L"settings", Tr(L"Settings"), false);
    title(L"files", Tr(L"Files"), false);
    // The entries from the right end leftwards: the reverse of kMenuBarItems' order, then the kept apps.
    float r = w - kEdge;
    auto entry = [&](const wchar_t* id, float width) {
        if (!Shows(id))
            return;
        items_.push_back({std::wstring(L"#") + id, r - width, r});
        r -= width;
    };
    entry(L"clock", std::ceil(TextWidth(clock_, false)) + 2 * kTitlePad);
    entry(L"control", kSlotW);
    entry(L"network", kSlotW);
    if (status_.battery) // the charge, then the symbol
        entry(L"battery", kBatteryW + 5 + std::ceil(TextWidth(Percent(status_), false) * kPercentPx / kTextPx) + 2 * kTitlePad - 4);
    if (btPresent_)
        entry(L"bluetooth", kSlotW);
    if (weather_.ok)
        entry(L"weather", 18 + 4 + std::ceil(TextWidth(Degrees(weather_.temp), false)) + 2 * kTitlePad);
    if (!ime_.empty())
        entry(L"ime", std::max(kSlotW, std::ceil(TextWidth(ime_, false)) + 2 * kTitlePad));
    for (size_t i = apps_.size(); i-- > 0;) {
        items_.push_back({L"#app:" + std::to_wstring(i), r - kSlotW, r});
        r -= kSlotW;
    }
}

int MenuBar::ItemAt(POINT px) const
{
    const float x = float(px.x) / scale_, y = float(px.y) / scale_;
    if (y < 0 || y > kHeight)
        return -1;
    for (size_t i = 0; i < items_.size(); ++i)
        if (x >= items_[i].left && x < items_[i].right)
            return items_[i].key == L"#battery" ? -1 : int(i); // the charge is only shown
    return -1;
}

void MenuBar::Paint(Canvas& c)
{
    // Transparent: the glass's measure decides the ink, region by region (its theme's ink and wash, which
    // Canvas switches where what is behind needs the other). Light and dark: the look decides it.
    const MenuBarStyle look = Look();
    const bool adaptive = look == MenuBarStyle::Transparent && !c.panel;
    const bool light = look == MenuBarStyle::Light;
    if (!adaptive) {
        c.ink.dark.clear();
        c.theme = Theme::For(light);
        c.inkDark = light ? 1.f : 0.f;
    }
    c.halo = look == MenuBarStyle::Transparent;
    const D2D1_COLOR_F ink = adaptive ? c.theme.text : light ? Rgba(0x000000, 0.86f) : Rgba(0xFFFFFF, 0.94f);
    // The plate under the pointer (pressed: deeper): a light wash of the ink's opposite (white over light ink).
    D2D1_COLOR_F plate = adaptive ? c.theme.hover : light ? Rgba(0x000000, 0.14f) : Rgba(0xFFFFFF, 0.40f);
    if (adaptive)
        plate.a = std::min(1.f, plate.a * 2.f);
    const float w = float(rect_.right - rect_.left) / scale_;
    if (look != MenuBarStyle::Transparent) // a hairline under the bar, as macOS draws it
        c.Fill(D2D1::RectF(0, kHeight - 0.5f, w, kHeight), 0, light ? Rgba(0x000000, 0.08f) : Rgba(0x000000, 0.35f));
    for (size_t i = 0; i < items_.size(); ++i) {
        const Item& it = items_[i];
        const float hot = int(i) == pressed_ ? 1.f : int(i) == hover_ ? 0.6f : 0.f;
        if (hot > 0) { // grey under the pointer, deeper while pressed
            D2D1_COLOR_F p = plate;
            p.a *= hot;
            c.Fill(D2D1::RectF(it.left, kPlateInset, it.right, kHeight - kPlateInset), kPlateR, p);
        }
        PaintEntry(c, it, ink);
    }
}

std::shared_ptr<const TrayIcon> MenuBar::TrayFor(size_t app) const
{
    return app < appIds_.size() && trayIconFor ? trayIconFor(appIds_[app].first, appIds_[app].second) : nullptr;
}

void MenuBar::TrayChanged()
{
    if (on_ && !apps_.empty())
        surface_.Invalidate();
}

// A kept app: its tray icon as the tray panel draws it (the picture it sends, a one-shade glyph in the
// ink the bar needs there, the red dot pulsing while it waits for attention); else its app's icon.
void MenuBar::PaintApp(Canvas& c, size_t i, float cx, float mid)
{
    const D2D1_RECT_F ir = D2D1::RectF(cx - kAppPx / 2, mid - kAppPx / 2, cx + kAppPx / 2, mid + kAppPx / 2);
    const std::shared_ptr<const TrayIcon> tray = TrayFor(i);
    if (tray && tray->image) {
        const float dark = c.DarkAt(ir), inked = !tray->inked ? 0.f : tray->inkedOnLight ? dark : 1 - dark;
        wchar_t key[64];
        if (inked < 0.999f)
            swprintf_s(key, L"menubar-tray|%llu|normal", tray->imageVersion), c.Image(key, *tray->image, ir, 1 - inked);
        if (inked > 0.001f)
            swprintf_s(key, L"menubar-tray|%llu|inked", tray->imageVersion), c.Image(key, *tray->inked, ir, inked);
        if (trayAttention && trayAttention(*tray)) {
            const float pulse = 0.72f + 0.28f * float(std::sin(c.now * 0.006));
            c.Fill(D2D1::RectF(ir.right - 3, ir.top - 2, ir.right + 3, ir.top + 4), 3, D2D1::ColorF(0.96f, 0.22f, 0.25f, pulse));
            c.Continue();
        }
        return;
    }
    if (i < appIcons_.size() && !appIcons_[i].Empty())
        c.Image(L"menubar-app|" + std::to_wstring(iconGen_) + L"|" + std::to_wstring(i), appIcons_[i], ir);
}

void MenuBar::PaintEntry(Canvas& c, const Item& it, D2D1_COLOR_F ink)
{
    const float mid = kHeight / 2, cx = (it.left + it.right) / 2;
    const D2D1_RECT_F all = D2D1::RectF(it.left, 0, it.right, kHeight), glyph = D2D1::RectF(cx - 9, mid - 9, cx + 9, mid + 9);
    D2D1_COLOR_F faint = ink;
    faint.a *= 0.45f;
    if (it.key.starts_with(L"#app:"))
        PaintApp(c, std::stoul(it.key.substr(5)), cx, mid);
    else if (it.key == L"#atrium") // where macOS has its apple: the name, in bold
        c.Text(L"Atrium", all, kTextPx, ink, DWRITE_FONT_WEIGHT_SEMI_BOLD, 1);
    else if (it.key == L"#settings")
        c.Text(Tr(L"Settings"), all, kTextPx, ink, DWRITE_FONT_WEIGHT_NORMAL, 1);
    else if (it.key == L"#files")
        c.Text(Tr(L"Files"), all, kTextPx, ink, DWRITE_FONT_WEIGHT_NORMAL, 1);
    else if (it.key == L"#clock")
        c.Text(clock_, all, kTextPx, ink, DWRITE_FONT_WEIGHT_NORMAL, 1);
    else if (it.key == L"#ime")
        c.Text(ime_, all, kTextPx, ink, DWRITE_FONT_WEIGHT_MEDIUM, 1);
    else if (it.key == L"#bluetooth")
        c.Glyph(L"\uE702", glyph, kGlyphPx, btOn_ ? ink : faint);
    else if (it.key == L"#weather") {
        const float l = it.left + kTitlePad;
        PaintWeatherSymbol(c, weather_.code, weather_.day, l + 9, mid, 16, ink);
        c.Text(Degrees(weather_.temp), D2D1::RectF(l + 22, 0, it.right, kHeight), kTextPx, ink);
    } else if (it.key == L"#network") {
        if (status_.airplane)
            c.Glyph(L"\uE709", glyph, kGlyphPx, ink);
        else if (status_.connected && !status_.wifi)
            c.Glyph(L"\uE839", glyph, kGlyphPx, ink);
        else {
            c.WifiFan(cx, mid, kFanR, status_.connected ? WifiSteps(status_.signal) : 0, ink);
        }
    } else if (it.key == L"#battery") {
        // As macOS with its percentage shown: "68%", then the symbol.
        const float right = it.right - kTitlePad + 2;
        c.Battery(D2D1::RectF(right - kBatteryW, mid - kBatteryW / 4, right, mid + kBatteryW / 4), status_.batteryPercent, status_.charging, ink);
        c.Text(Percent(status_), D2D1::RectF(it.left, 0, right - kBatteryW - 5, kHeight), kPercentPx, ink, DWRITE_FONT_WEIGHT_MEDIUM, 2);
    } else if (it.key == L"#control") { // the control centre's two switches: light outlines, as macOS's
        const float l = cx - 7, r = cx + 7;
        c.Stroke(D2D1::RectF(l, mid - 5.6f, r, mid - 0.9f), 2.35f, ink, 1.1f);
        c.Stroke(D2D1::RectF(l, mid + 0.9f, r, mid + 5.6f), 2.35f, ink, 1.1f);
        c.Circle(l + 2.35f, mid - 3.25f, 1.5f, ink);
        c.Circle(r - 2.35f, mid + 3.25f, 1.5f, ink);
    }
}

bool MenuBar::Message(UINT m, WPARAM w, LPARAM l, LRESULT& result)
{
    if (m == AppBarNotice() && AppBarNotice()) {
        if (w == ABN_POSCHANGED)
            Place();
        else if (w == ABN_FULLSCREENAPP) {
            fullScreen_ = l != 0;
            UpdateShown();
        }
        return true;
    }
    // Windows' light or dark mode changed: the system style turns with it.
    if (m == WM_SETTINGCHANGE && style_ == MenuBarStyle::System && l && wcscmp(reinterpret_cast<const wchar_t*>(l), L"ImmersiveColorSet") == 0) {
        if (const bool light = SystemUsesLight(); light != systemLight_) {
            systemLight_ = light;
            if (on_)
                ApplyBackdrop(), surface_.Invalidate();
        }
        return false;
    }
    if (m == WeatherNotice() && WeatherNotice()) {
        if (weatherSource_)
            weather_ = weatherSource_->Latest();
        Layout();
        surface_.Invalidate();
        return true;
    }
    if (m == IconsNotice() && IconsNotice()) {
        const std::unique_ptr<std::vector<IconImage>> icons = TakePosted<std::vector<IconImage>>(l);
        if (w == iconGen_ && icons->size() == apps_.size()) {
            appIcons_ = std::move(*icons);
            surface_.Invalidate();
        }
        return true;
    }
    if (m == RadioNotice() && RadioNotice()) {
        if (btPresent_ != (w != 0) || btOn_ != (l != 0)) {
            btPresent_ = w != 0, btOn_ = l != 0;
            Layout();
            surface_.Invalidate();
        }
        return true;
    }
    switch (m) {
    case WM_TIMER: return TimerMessage(w);
    case WM_DISPLAYCHANGE:
    case WM_DPICHANGED:
        Place();
        result = 0;
        return true;
    default: return MouseMessage(m, POINT{GET_X_LPARAM(l), GET_Y_LPARAM(l)});
    }
}

bool MenuBar::TimerMessage(WPARAM w)
{
    if (w == kClockTimer) {
        if (std::wstring now = Clock(); now != clock_) {
            clock_ = std::move(now);
            Layout();
            surface_.Invalidate();
        }
        return true;
    }
    return false;
}

bool MenuBar::MouseMessage(UINT m, POINT pt)
{
    switch (m) {
    case WM_MOUSEMOVE: {
        if (!tracking_) {
            TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, surface_.Hwnd(), 0};
            tracking_ = TrackMouseEvent(&tme) != FALSE;
        }
        if (const int i = ItemAt(pt); i != hover_) {
            hover_ = i;
            surface_.Invalidate();
        }
        return true;
    }
    case WM_MOUSELEAVE:
        tracking_ = false;
        if (pressed_ >= 0 || hover_ >= 0)
            pressed_ = hover_ = -1, surface_.Invalidate();
        return true;
    case WM_LBUTTONDOWN: {
        const int i = ItemAt(pt);
        if (i >= 0) {
            pressed_ = i;
            surface_.Invalidate();
        }
        return true;
    }
    case WM_LBUTTONUP: {
        const int i = ItemAt(pt);
        const bool same = i >= 0 && i == pressed_;
        pressed_ = -1;
        surface_.Invalidate();
        if (same)
            Press(i);
        return true;
    }
    case WM_RBUTTONDOWN: return true;
    case WM_RBUTTONUP: { // a kept app's tray icon: its own menu, as in the tray
        const int i = ItemAt(pt);
        if (i >= 0 && items_[size_t(i)].key.starts_with(L"#app:"))
            if (const auto tray = TrayFor(std::stoul(items_[size_t(i)].key.substr(5))); tray && onTrayClick)
                onTrayClick(*tray, EntryRect(items_[size_t(i)].key), true);
        return true;
    }
    default: return false;
    }
}

// A right-hand entry: its panel opens below it.
void MenuBar::Press(int index)
{
    const std::wstring key = items_[size_t(index)].key;
    const RECT anchor = EntryRect(key);
    if (key.starts_with(L"#app:")) { // its tray icon's click when it has one, as in the tray; else the app
        const size_t i = std::stoul(key.substr(5));
        if (const auto tray = TrayFor(i); tray && onTrayClick)
            onTrayClick(*tray, anchor, false);
        else if (i < apps_.size() && onApp)
            onApp(apps_[i]);
    } else if (key == L"#atrium" && onAtrium)
        onAtrium();
    else if (key == L"#settings" && onSettings)
        onSettings();
    else if (key == L"#files" && onFiles)
        onFiles();
    else if (key == L"#clock" && onClock)
        onClock(anchor, rect_);
    else if (key == L"#network" && onWifi)
        onWifi(anchor, rect_);
    else if (key == L"#bluetooth" && onBluetooth)
        onBluetooth(anchor, rect_);
    else if (key == L"#control" && onControl)
        onControl(anchor, rect_);
    else if (key == L"#weather" && onWeather)
        onWeather();
    else if (key == L"#ime" && onIme)
        onIme();
}

} // namespace atrium
