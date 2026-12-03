// The menu bar at the top of the main display, after macOS's: Atrium at the left, where macOS has its
// Apple menu (a click opens Atrium's settings), and on the right the entries chosen in menuBarItems
// (input method, weather, Bluetooth, battery, network, the control centre, the clock), with the
// apps kept on it (menuBarApps) to their left: an app with a tray icon shows that icon as the tray
// panel does (its live picture, the red dot while it waits for attention, its clicks and its menu),
// others their app's icon. An app bar:
// it keeps its strip of the screen, so maximized windows end below it; a full-screen app in front
// has the screen and the bar goes meanwhile. Three looks (menuBarStyle): light and dark (the
// system's acrylic blur of what is behind, tinted), transparent (no backdrop; the ink follows what is
// behind it region by region, as the bar's popups do: an invisible piece of the bar's glass measures it).
// Everything is drawn in the one ink of the look, as macOS draws its menu bar.
#pragma once

#include "icon_image.h"
#include "pinned_app.h"
#include "shell/weather.h"
#include "status.h"
#include "ui/surface.h"

#include <windows.h>

#include <functional>
#include <memory>
#include <utility>
#include <string>
#include <thread>
#include <vector>

namespace atrium {

struct TrayIcon;

// System: light or dark as Windows' own taskbar is (SystemUsesLightTheme), following it as it changes.
enum class MenuBarStyle { Light, Dark, Transparent, System };

constexpr MenuBarStyle ParseMenuBarStyle(std::wstring_view name)
{
    return name == L"dark"        ? MenuBarStyle::Dark :
           name == L"transparent" ? MenuBarStyle::Transparent :
           name == L"system"      ? MenuBarStyle::System :
                                    MenuBarStyle::Light;
}

class MenuBar {
public:
    explicit MenuBar(HINSTANCE instance);
    ~MenuBar();
    MenuBar(const MenuBar&) = delete;
    MenuBar& operator=(const MenuBar&) = delete;

    // On or off, its look, its entries (kMenuBarItems ids) and the apps kept on it. UI thread.
    void Apply(bool on, MenuBarStyle style, const std::vector<std::wstring>& items, const std::vector<PinnedApp>& apps);
    bool On() const { return on_; }
    // Displays, scaling or the work area changed: placed again.
    void RefreshDisplays();
    void SetStatus(const SystemStatus& status);
    void SetIme(const std::wstring& glyph);
    // The bar's glass on screen (popups open below it), and an entry's ("#control", "#clock").
    RECT BarRect() const { return rect_; }
    RECT EntryRect(const std::wstring& key) const;

    // The control centre, or its Wi-Fi or Bluetooth page alone (the network and Bluetooth entries).
    std::function<void(RECT anchor, RECT bar)> onControl, onWifi, onBluetooth, onClock;
    std::function<void()> onIme, onAtrium, onSettings, onFiles, onWeather;
    std::function<void(const PinnedApp& app)> onApp; // a kept app: to its window, or started
    // A kept app's program (lower case; empty for a packaged app) and package family (lower case).
    std::function<std::pair<std::wstring, std::wstring>(const PinnedApp& app)> appIdentity;
    // Its tray icon now (TrayModel), null when it has none; whether that waits for attention; a click on it.
    std::function<std::shared_ptr<const TrayIcon>(const std::wstring& exe, const std::wstring& family)> trayIconFor;
    std::function<bool(const TrayIcon& icon)> trayAttention;
    std::function<void(const TrayIcon& icon, RECT cell, bool right)> onTrayClick;
    // The tray's icons or the apps' attention changed: the kept apps are drawn again.
    void TrayChanged();

private:
    struct Item {
        std::wstring key; // left: "#atrium", "#settings", "#files"; right: "#ime", "#weather", "#bluetooth", ...
        float left = 0, right = 0; // DIP
    };

    static void CALLBACK ForegroundEvent(HWINEVENTHOOK, DWORD, HWND, LONG idObject, LONG, DWORD, DWORD);
    bool Message(UINT m, WPARAM w, LPARAM l, LRESULT& result);
    bool MouseMessage(UINT m, POINT pt);
    bool TimerMessage(WPARAM w);
    void Paint(Canvas& c);
    void PaintEntry(Canvas& c, const Item& it, D2D1_COLOR_F ink);
    void Layout();
    void Place();
    void UpdateShown();
    void UpdateAppBar(bool on);
    void ApplyBackdrop();
    void UpdateSources(); // the weather and the radios are read while their entries show
    void StopRadios();
    void LoadAppIcons(); // the kept apps' icons, read on a worker
    int ItemAt(POINT px) const;
    std::shared_ptr<const TrayIcon> TrayFor(size_t app) const;
    void PaintApp(Canvas& c, size_t i, float cx, float mid);
    void Press(int index);
    std::wstring Clock() const;
    float TextWidth(const std::wstring& s, bool bold) const; // DIP
    bool Shows(const wchar_t* id) const;

    Surface surface_;
    bool on_ = false;
    bool shown_ = false;     // on screen (not stepped aside for a full-screen app)
    bool fullScreen_ = false; // ABN_FULLSCREENAPP
    MenuBarStyle style_ = MenuBarStyle::Light; // as chosen
    bool systemLight_ = true;                  // Windows' theme, for MenuBarStyle::System
    MenuBarStyle Look() const { return style_ != MenuBarStyle::System ? style_ : systemLight_ ? MenuBarStyle::Light : MenuBarStyle::Dark; }
    std::vector<std::wstring> shownItems_;
    bool appBar_ = false;
    RECT rect_{};    // screen px
    HMONITOR monitor_ = nullptr;
    float scale_ = 1;
    std::vector<Item> items_;
    int pressed_ = -1; // the entry held down
    int hover_ = -1;   // the entry under the pointer (a grey plate answers it)
    bool tracking_ = false;
    SystemStatus status_;
    std::wstring ime_;
    std::wstring clock_;
    HWINEVENTHOOK hook_ = nullptr;
    winrt::com_ptr<IDWriteFactory> dwrite_; // measuring the titles
    std::unique_ptr<WeatherSource> weatherSource_;
    Weather weather_;
    // Bluetooth: read on a worker every little while (the radio APIs block).
    std::thread radioThread_;
    HANDLE radioQuit_ = nullptr;
    bool btPresent_ = false, btOn_ = false;
    std::vector<PinnedApp> apps_;
    std::vector<std::pair<std::wstring, std::wstring>> appIds_; // appIdentity of each
    std::vector<IconImage> appIcons_; // by apps_, once read (empty meanwhile)
    unsigned iconGen_ = 0;            // a new list of apps: icons read anew (and cached under a new key)
    std::thread iconThread_;
};

} // namespace atrium
