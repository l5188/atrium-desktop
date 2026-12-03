// Launchpad's category pill bar, inline category creation/renaming, and category membership actions.
#include "ui/launchpad.h"

#include "clock.h"
#include "localization.h"
#include "log.h"
#include "shell/launchpad_categories.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <utility>

namespace atrium {

namespace {

constexpr float kBarSidePad = 24.f;
constexpr float kSearchTop = 34.f;
constexpr float kSearchH = 34.f;
constexpr float kPillH = 30.f;
constexpr float kPillGap = 6.f;
constexpr float kAddSize = 30.f;
constexpr double kOpenMs = 300.0;
constexpr double kCatRevealMs = 200.0;
constexpr float kLabel = 12.5f, kLabelH = 18.f, kLabelGap = 8.f; // as launchpad.cpp's tiles

D2D1_COLOR_F Alpha(D2D1_COLOR_F c, float a) { return D2D1::ColorF(c.r, c.g, c.b, c.a * a); }

void EraseAppFromCategoryFolders(LaunchpadCategory& cat, std::wstring_view appId)
{
    for (size_t fi = cat.folders.size(); fi-- > 0;) {
        auto& apps = cat.folders[fi].apps;
        if (std::ranges::find(apps, appId) == apps.end())
            continue;
        std::erase(apps, appId);
        const std::wstring fid = cat.folders[fi].id;
        if (apps.size() == 1) {
            const std::wstring survivor = apps.front();
            auto at = std::ranges::find(cat.order, fid);
            if (at != cat.order.end())
                *at = survivor;
            else
                cat.order.push_back(survivor);
            cat.folders.erase(cat.folders.begin() + ptrdiff_t(fi));
        } else if (apps.empty()) {
            std::erase(cat.order, fid);
            cat.folders.erase(cat.folders.begin() + ptrdiff_t(fi));
        }
    }
}

} // namespace

void Launchpad::BuildStartFolderMap()
{
    appStartFolder_.clear();
    for (const CatalogFolder& folder : catalog_.StartFolders())
        for (const CatalogApp& app : folder.apps)
            appStartFolder_.try_emplace(app.id, folder.name);
}

std::wstring_view Launchpad::StartFolderFor(const std::wstring& id) const
{
    const auto it = appStartFolder_.find(id);
    return it != appStartFolder_.end() ? std::wstring_view(it->second) : std::wstring_view{};
}

const LaunchpadCategory* Launchpad::ActiveCategory() const
{
    if (activeCategory_ == kAllCategoryId)
        return nullptr;
    for (const LaunchpadCategory& c : layout_.categories)
        if (c.id == activeCategory_)
            return &c;
    return nullptr;
}

LaunchpadCategory* Launchpad::ActiveCategoryMutable()
{
    if (activeCategory_ == kAllCategoryId)
        return nullptr;
    for (LaunchpadCategory& c : layout_.categories)
        if (c.id == activeCategory_)
            return &c;
    return nullptr;
}

std::vector<std::wstring>& Launchpad::ActiveOrder()
{
    if (LaunchpadCategory* cat = ActiveCategoryMutable())
        return cat->order;
    return layout_.order;
}

std::vector<LaunchpadFolder>& Launchpad::ActiveFolders()
{
    if (LaunchpadCategory* cat = ActiveCategoryMutable())
        return cat->folders;
    return layout_.folders;
}

void Launchpad::SaveLayout(bool categoryMutation)
{
    if (categoryMutation)
        layout_.categoriesInitialized = true;
    layout_.Clamp();
    if (layout_.categoriesInitialized) {
        SaveLaunchpadLayout(layout_);
        return;
    }
    LaunchpadLayout rootOnly = layout_;
    rootOnly.categories.clear();
    SaveLaunchpadLayout(rootOnly);
}

std::wstring Launchpad::CategoryTitle(const LaunchpadCategory& cat) const
{
    return !cat.name.empty() ? cat.name : Tr(PresetCategoryTitleKey(cat.preset), L"launchpad");
}

int Launchpad::EditCategoryHitId() const
{
    if (inlineEdit_ != InlineEdit::RenameCategory)
        return kGlass;
    for (size_t i = 0; i < layout_.categories.size(); ++i)
        if (layout_.categories[i].id == editCatId_)
            return kCatBase - (1 + int(i));
    return kGlass;
}

void Launchpad::ShowCategory(const std::wstring& id)
{
    if (id == activeCategory_ && openFolder_.empty())
        return;
    if (inlineEdit_ != InlineEdit::None)
        FinishInlineEdit(false);
    openFolder_.clear();
    activeCategory_ = id;
    tilePos_.clear();
    Split();
    page_ = 0;
    pageShown_ = 0.f;
    pageSpeed_ = 0.f;
    sel_ = hover_ = pressed_ = -1;
    hoverHit_ = kGlass;
    tipText_.clear();
    tipRect_ = {};
    hoverAnim_.clear();
    ensureCatVisible_ = true;
    gridRevealMs_ = ClockMs();
    UpdatePageTargets(true);
    surface_.Invalidate();
}

bool Launchpad::ScrollCategories(int delta)
{
    if (!query_.empty() || !openFolder_.empty() || catMaxScroll_ <= 0.f)
        return false;
    catScrollX_ = std::clamp(catScrollX_ - float(delta) * 0.4f, 0.f, catMaxScroll_);
    surface_.Invalidate();
    return true;
}

void Launchpad::PaintOneCategoryPill(Canvas& c, const Theme& t, D2D1_RECT_F pill, D2D1_RECT_F barClip, const std::wstring& label, int hitId, int catIndex,
                                     bool active, bool editing, float shown)
{
    const D2D1_RECT_F vis = D2D1::RectF(std::max(pill.left, barClip.left), pill.top, std::min(pill.right, barClip.right), pill.bottom);
    if (vis.right > vis.left) {
        hits_.push_back({vis, hitId});
        if (catIndex >= 0)
            catDragPills_.push_back({vis, catIndex});
    }
    if (editing) {
        catEditRect_ = pill;
        c.Fill(pill, 15.f, Alpha(t.hover, 1.5f));
        c.Stroke(pill, 15.f, Alpha(t.accent, 0.85f), 1.5f);
        PaintInlineText(c, t, pill, 12.5f, Tr(L"Category name"), shown);
        return;
    }
    const bool dragTarget = catIndex >= 0 && lifted_ >= 0 && Arranging() && catDragHover_ == catIndex;
    const float hv = Hover(c, hitId, hoverHit_ == hitId && lifted_ < 0);
    const float dt = catIndex >= 0 ? Hover(c, hitId - 1000, dragTarget) : 0.f;
    if (dt > 0.001f)
        c.BeginGroup(1.f, 1.f + 0.05f * dt, (pill.left + pill.right) * 0.5f, (pill.top + pill.bottom) * 0.5f);
    if (active) {
        c.Fill(pill, 15.f, Alpha(t.text, 0.14f * (1.f - dt)));
        c.Stroke(pill, 15.f, Alpha(t.text, 0.16f * (1.f - dt)), 1.f);
    } else if (hv > 0.001f) {
        c.Fill(pill, 15.f, Alpha(t.hover, hv * (1.f - dt)));
    }
    if (dt > 0.001f) {
        c.Fill(pill, 15.f, Alpha(t.accent, 0.24f * dt));
        c.Stroke(pill, 15.f, Alpha(t.accent, 0.90f * dt), 1.5f);
    }
    const D2D1_COLOR_F ink = (active || dragTarget || hv > 0.3f) ? t.text : t.subtext;
    c.Text(label, pill, 12.5f, ink, active ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL, 1);
    if (dt > 0.001f)
        c.EndGroup();
}

void Launchpad::PaintNewCategoryPill(Canvas& c, const Theme& t, D2D1_RECT_F editRect, D2D1_RECT_F barClip, float shown)
{
    catEditRect_ = editRect;
    const D2D1_RECT_F vis = D2D1::RectF(std::max(editRect.left, barClip.left), editRect.top, std::min(editRect.right, barClip.right), editRect.bottom);
    if (vis.right > vis.left)
        hits_.push_back({vis, kCatEditBox});
    c.Fill(editRect, 15.f, Alpha(t.hover, 1.5f));
    c.Stroke(editRect, 15.f, Alpha(t.accent, 0.85f), 1.5f);
    PaintInlineText(c, t, editRect, 12.5f, Tr(L"New category"), shown);
}

void Launchpad::PaintAddCategoryButton(Canvas& c, const Theme& t, D2D1_RECT_F addRect, D2D1_RECT_F barClip)
{
    const D2D1_RECT_F visAdd = D2D1::RectF(std::max(addRect.left, barClip.left), addRect.top, std::min(addRect.right, barClip.right), addRect.bottom);
    if (visAdd.right > visAdd.left)
        hits_.push_back({visAdd, kCatAdd});
    const float hvAdd = Hover(c, kCatAdd, hoverHit_ == kCatAdd && lifted_ < 0);
    c.Fill(addRect, 15.f, Alpha(t.hover, 0.9f + 0.6f * hvAdd));
    c.Stroke(addRect, 15.f, Alpha(t.text, 0.12f + 0.10f * hvAdd), 1.f);
    c.Glyph(L"\uE710", addRect, 12.f, hvAdd > 0.3f ? t.text : t.subtext);
}

void Launchpad::PaintCategoryBar(Canvas& c, const Theme& t, float shown)
{
    const float yTop = kSearchTop + kSearchH + 12.f;
    const float barLeft = kBarSidePad;
    const float barRight = w_ - kBarSidePad;
    const float availW = std::max(1.f, barRight - barLeft);
    catBarRect_ = D2D1::RectF(barLeft, yTop, barRight, yTop + kPillH);

    struct PillSpec {
        std::wstring label;
        float width = 46.f;
        int hitId = kGlass;
        int catIndex = -1;
        bool active = false;
        bool editing = false;
    };
    std::vector<PillSpec> pills;
    pills.reserve(1 + layout_.categories.size());

    auto measureEditW = [&](const wchar_t* placeholder) {
        const std::wstring text = nameDraft_.empty() && composition_.empty() ? std::wstring(placeholder) : nameDraft_ + composition_;
        return std::clamp(std::max(96.f, c.TextWidth(text, 12.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 28.f), 96.f, 200.f);
    };

    const bool allActive = activeCategory_ == kAllCategoryId;
    const std::wstring allLabel = Tr(L"All", L"launchpad");
    const float allW = std::max(46.f, c.TextWidth(allLabel, 12.5f, allActive ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL) + 24.f);
    pills.push_back({allLabel, allW, kCatBase, -1, allActive, false});

    for (size_t i = 0; i < layout_.categories.size(); ++i) {
        const LaunchpadCategory& cat = layout_.categories[i];
        const bool active = activeCategory_ == cat.id;
        const bool editing = inlineEdit_ == InlineEdit::RenameCategory && editCatId_ == cat.id;
        const std::wstring label = CategoryTitle(cat);
        const float width = editing ? measureEditW(Tr(L"Category name")) :
                                      std::max(46.f, c.TextWidth(label, 12.5f, active ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL) + 24.f);
        pills.push_back({label, width, kCatBase - (1 + int(i)), int(i), active, editing});
    }

    const bool addingNew = inlineEdit_ == InlineEdit::NewCategory;
    const float newPillW = addingNew ? measureEditW(Tr(L"New category")) : 0.f;

    float totalW = 0.f;
    float focusX0 = 0.f, focusX1 = 0.f;
    bool hasFocus = false;
    for (const PillSpec& p : pills) {
        if (p.editing || (!hasFocus && p.active)) {
            focusX0 = totalW;
            focusX1 = totalW + p.width;
            hasFocus = p.editing || p.active;
        }
        totalW += p.width + kPillGap;
    }
    if (addingNew) {
        focusX0 = totalW;
        focusX1 = totalW + newPillW;
        hasFocus = true;
        totalW += newPillW + kPillGap;
    }
    totalW += kAddSize;

    catMaxScroll_ = std::max(0.f, totalW - availW);
    catScrollX_ = std::clamp(catScrollX_, 0.f, catMaxScroll_);
    if (ensureCatVisible_) {
        if (hasFocus)
            catScrollX_ = std::clamp(catScrollX_ > focusX0 ? focusX0 : focusX1 > catScrollX_ + availW ? focusX1 - availW : catScrollX_, 0.f, catMaxScroll_);
        ensureCatVisible_ = false;
    }

    float x = totalW <= availW ? barLeft + (availW - totalW) * 0.5f : barLeft - catScrollX_;
    c.Clip(catBarRect_);
    for (const PillSpec& p : pills) {
        const D2D1_RECT_F pill = D2D1::RectF(x, yTop, x + p.width, yTop + kPillH);
        PaintOneCategoryPill(c, t, pill, catBarRect_, p.label, p.hitId, p.catIndex, p.active, p.editing, shown);
        x += p.width + kPillGap;
    }
    if (addingNew) {
        PaintNewCategoryPill(c, t, D2D1::RectF(x, yTop, x + newPillW, yTop + kPillH), catBarRect_, shown);
        x += newPillW + kPillGap;
    }
    PaintAddCategoryButton(c, t, D2D1::RectF(x, yTop, x + kAddSize, yTop + kPillH), catBarRect_);
    c.Unclip();
}

void Launchpad::OpenCategoryMenu(int catIndex, POINT screen)
{
    if (!menu)
        return;
    menuOpen_ = true;
    hover_ = -1;
    hoverHit_ = kGlass;
    tipText_.clear();
    tipRect_ = {};
    surface_.Invalidate();

    if (catIndex < 0) {
        std::vector<MenuEntry> entries = {{Tr(L"New category"), 1}, {}, {Tr(L"Reset default categories"), 2}};
        menu->Open(
            std::move(entries), screen, MenuPlace::Below,
            [this](int cmd) {
                if (cmd == 1)
                    StartCategoryEdit(InlineEdit::NewCategory, {});
                else if (cmd == 2)
                    ResetDefaultCategories();
            },
            [this] { RestoreFocusAfterMenu(); });
        return;
    }
    if (catIndex >= int(layout_.categories.size())) {
        menuOpen_ = false;
        return;
    }
    const std::wstring catId = layout_.categories[size_t(catIndex)].id;
    std::vector<MenuEntry> entries = {
        {Tr(L"Rename"), 1},
        {Tr(L"Move left"), 2, false, catIndex <= 0},
        {Tr(L"Move right"), 3, false, catIndex + 1 >= int(layout_.categories.size())},
        {},
        {Tr(L"Delete category"), 4},
        {},
        {Tr(L"Reset default categories"), 5},
    };
    menu->Open(
        std::move(entries), screen, MenuPlace::Below,
        [this, catIndex, catId](int cmd) {
            if (cmd == 1)
                StartCategoryEdit(InlineEdit::RenameCategory, catId);
            else if (cmd == 2)
                MoveCategory(catIndex, -1);
            else if (cmd == 3)
                MoveCategory(catIndex, 1);
            else if (cmd == 4)
                DeleteCategory(catIndex);
            else if (cmd == 5)
                ResetDefaultCategories();
        },
        [this] { RestoreFocusAfterMenu(); });
}

void Launchpad::StartCategoryEdit(InlineEdit mode, const std::wstring& catId)
{
    if (!query_.empty() || !openFolder_.empty())
        return;
    if (inlineEdit_ != InlineEdit::None)
        FinishInlineEdit(false);
    inlineEdit_ = mode;
    editCatId_ = catId;
    searchFocused_ = false;
    hover_ = -1;
    hoverHit_ = kGlass;
    tipText_.clear();
    tipRect_ = {};
    composition_.clear();
    if (mode == InlineEdit::NewCategory) {
        nameDraft_.clear();
    } else {
        const auto it = std::ranges::find(layout_.categories, catId, &LaunchpadCategory::id);
        nameDraft_ = it != layout_.categories.end() ? CategoryTitle(*it) : std::wstring{};
    }
    ensureCatVisible_ = true;
    if (const UINT blink = GetCaretBlinkTime(); blink != INFINITE)
        SetTimer(surface_.Hwnd(), kCaretTimer, std::max(1u, blink), nullptr);
    PlaceIme();
    surface_.Invalidate();
}

void Launchpad::FinishInlineEdit(bool commit)
{
    if (inlineEdit_ == InlineEdit::None)
        return;
    const InlineEdit mode = inlineEdit_;
    const std::wstring targetId = editCatId_;
    inlineEdit_ = InlineEdit::None;
    editCatId_.clear();
    composition_.clear();

    const size_t a = nameDraft_.find_first_not_of(L" \t\r\n");
    const size_t b = nameDraft_.find_last_not_of(L" \t\r\n");
    const std::wstring clean = a == std::wstring::npos ? std::wstring{} : nameDraft_.substr(a, b - a + 1);
    nameDraft_.clear();

    if (commit) {
        if (mode == InlineEdit::Folder && IsCustomFolder(openFolder_)) {
            for (LaunchpadFolder& f : ActiveFolders()) {
                if (f.id == openFolder_) {
                    f.name = clean;
                    break;
                }
            }
            SaveLayout(activeCategory_ != kAllCategoryId);
            Split();
        } else if (mode == InlineEdit::NewCategory && !clean.empty()) {
            LaunchpadCategory created;
            created.id = layout_.NewCategoryId();
            created.name = clean;
            layout_.categories.push_back(std::move(created));
            const std::wstring newId = layout_.categories.back().id;
            SaveLayout(true);
            ShowCategory(newId);
            return;
        } else if (mode == InlineEdit::RenameCategory) {
            for (LaunchpadCategory& c : layout_.categories) {
                if (c.id == targetId) {
                    if (!clean.empty() || !c.preset.empty()) {
                        c.name = clean;
                        SaveLayout(true);
                    }
                    break;
                }
            }
        }
    }
    surface_.Invalidate();
}

void Launchpad::MoveCategory(int index, int delta)
{
    const int target = index + delta;
    if (index < 0 || target < 0 || index >= int(layout_.categories.size()) || target >= int(layout_.categories.size()))
        return;
    std::swap(layout_.categories[size_t(index)], layout_.categories[size_t(target)]);
    SaveLayout(true);
    ensureCatVisible_ = true;
    surface_.Invalidate();
}

void Launchpad::DeleteCategory(int index)
{
    if (index < 0 || index >= int(layout_.categories.size()))
        return;
    const std::wstring deletedId = layout_.categories[size_t(index)].id;
    if (inlineEdit_ != InlineEdit::None && editCatId_ == deletedId)
        FinishInlineEdit(false);
    layout_.categories.erase(layout_.categories.begin() + ptrdiff_t(index));
    SaveLayout(true);
    if (activeCategory_ == deletedId) {
        ShowCategory(kAllCategoryId);
        return;
    }
    surface_.Invalidate();
}

void Launchpad::ResetDefaultCategories()
{
    if (inlineEdit_ != InlineEdit::None)
        FinishInlineEdit(false);
    layout_.categories = DefaultLaunchpadCategories();
    SaveLayout(true);
    if (activeCategory_ != kAllCategoryId && !ActiveCategory()) {
        ShowCategory(kAllCategoryId);
        return;
    }
    tilePos_.clear();
    Split();
    page_ = std::clamp(page_, 0, Pages() - 1);
    pageShown_ = float(page_);
    pageSpeed_ = 0.f;
    ensureCatVisible_ = true;
    UpdatePageTargets(true);
    surface_.Invalidate();
}

void Launchpad::AddAppToCategory(const std::wstring& catId, const std::wstring& appId, bool apply)
{
    if (appId.empty() || appId.starts_with(L'#'))
        return;
    for (LaunchpadCategory& cat : layout_.categories) {
        if (cat.id != catId)
            continue;
        std::erase(cat.excluded, appId);
        if (std::ranges::find(cat.pinned, appId) == cat.pinned.end())
            cat.pinned.push_back(appId);
        const bool inFolder = std::ranges::any_of(cat.folders, [&](const LaunchpadFolder& f) { return std::ranges::find(f.apps, appId) != f.apps.end(); });
        if (!inFolder && std::ranges::find(cat.order, appId) == cat.order.end())
            cat.order.push_back(appId);
        if (!apply)
            return;
        SaveLayout(true);
        if (activeCategory_ == catId)
            Split();
        surface_.Invalidate();
        return;
    }
}

void Launchpad::RemoveAppFromCategory(const std::wstring& catId, const std::wstring& appId, bool apply)
{
    for (LaunchpadCategory& cat : layout_.categories) {
        if (cat.id != catId)
            continue;
        std::erase(cat.pinned, appId);
        EraseAppFromCategoryFolders(cat, appId);
        std::erase(cat.order, appId);
        if (!cat.preset.empty()) {
            const auto it = std::ranges::find(apps_, appId, &CatalogApp::id);
            if (it != apps_.end() && ClassifyLaunchpadPreset(*it, StartFolderFor(appId)) == cat.preset &&
                std::ranges::find(cat.excluded, appId) == cat.excluded.end())
                cat.excluded.push_back(appId);
        }
        if (!apply)
            return;
        SaveLayout(true);
        if (activeCategory_ == catId) {
            Split();
            if (!openFolder_.empty() && (!FolderApps(openFolder_) || FolderApps(openFolder_)->empty()))
                openFolder_.clear();
            page_ = std::clamp(page_, 0, Pages() - 1);
            pageShown_ = float(page_);
            pageSpeed_ = 0.f;
            UpdatePageTargets(true);
        }
        surface_.Invalidate();
        return;
    }
}

bool Launchpad::ShowsAddTile() const
{
    return !Picking() && activeCategory_ != kAllCategoryId && ActiveCategory() && query_.empty() && openFolder_.empty() && lifted_ < 0;
}

void Launchpad::StartPicking()
{
    const LaunchpadCategory* cat = ActiveCategory();
    if (!cat || closing_)
        return;
    if (inlineEdit_ != InlineEdit::None)
        FinishInlineEdit(false);
    picked_.clear();
    pickOrder_.clear();
    for (const CatalogApp& app : apps_)
        if (!Hidden(app.id) && AppInLaunchpadCategory(app, StartFolderFor(app.id), *cat))
            picked_.insert(app.id);
    pickedBefore_ = picked_;
    const std::wstring catId = cat->id;
    query_.clear();
    composition_.clear();
    searchFocused_ = false;
    ShowCategory(kAllCategoryId);
    pickCategory_ = catId;
    surface_.Invalidate();
}

void Launchpad::Pick(RECT work, std::wstring title, const std::vector<std::wstring>& chosen, PickDone done)
{
    Open(work, GetForegroundWindow());
    if (!surface_.Visible()) {
        done(std::nullopt);
        return;
    }
    pickTitle_ = std::move(title);
    pickDone_ = std::move(done);
    pickChosen_.clear();
    for (const std::wstring& id : chosen)
        if (std::ranges::any_of(apps_, [&](const CatalogApp& a) { return a.id == id; }) && picked_.insert(id).second)
            pickChosen_.push_back(id);
    pickedBefore_ = picked_;
    pickCategory_ = kExternalPick;
    surface_.Invalidate();
    Log(L"launchpad: choosing apps (%s)", pickTitle_.c_str());
}

void Launchpad::FinishExternalPick(bool commit)
{
    std::optional<std::vector<CatalogApp>> picked;
    if (commit) {
        picked.emplace();
        std::vector<std::wstring> order = pickChosen_;
        order.insert(order.end(), pickOrder_.begin(), pickOrder_.end());
        std::set<std::wstring> done;
        for (const std::wstring& id : order)
            if (picked_.contains(id) && done.insert(id).second)
                if (const auto app = std::ranges::find(apps_, id, &CatalogApp::id); app != apps_.end())
                    picked->push_back(*app);
    }
    pickCategory_.clear();
    picked_.clear();
    pickedBefore_.clear();
    pickOrder_.clear();
    pickChosen_.clear();
    auto report = std::exchange(pickDone_, {});
    Close(false);
    Log(L"launchpad: %s", picked ? L"apps chosen" : L"choosing apps cancelled");
    if (report)
        report(std::move(picked));
}

void Launchpad::FinishPicking(bool commit)
{
    if (!Picking())
        return;
    if (pickCategory_ == kExternalPick) {
        FinishExternalPick(commit);
        return;
    }
    const std::wstring catId = std::exchange(pickCategory_, std::wstring{});
    if (commit) {
        size_t added = 0, removed = 0;
        std::set<std::wstring> done;
        for (const std::wstring& id : pickOrder_) {
            if (picked_.contains(id) && !pickedBefore_.contains(id) && done.insert(id).second) {
                AddAppToCategory(catId, id, false);
                ++added;
            }
        }
        for (const std::wstring& id : pickedBefore_) {
            if (!picked_.contains(id)) {
                RemoveAppFromCategory(catId, id, false);
                ++removed;
            }
        }
        if (added || removed) {
            SaveLayout(true);
            Log(L"launchpad: %zu app(s) added to %s, %zu removed", added, catId.c_str(), removed);
        }
    }
    picked_.clear();
    pickedBefore_.clear();
    pickOrder_.clear();
    query_.clear();
    composition_.clear();
    searchFocused_ = false;
    const bool exists = std::ranges::find(layout_.categories, catId, &LaunchpadCategory::id) != layout_.categories.end();
    ShowCategory(exists ? catId : std::wstring(kAllCategoryId));
}

void Launchpad::TogglePicked(const std::wstring& appId)
{
    if (appId.empty() || appId.starts_with(L'#'))
        return;
    if (picked_.erase(appId) == 0) {
        picked_.insert(appId);
        pickOrder_.push_back(appId);
    }
    surface_.Invalidate();
}

// After a category's apps: a plate with a plus, "Add apps" under it.
void Launchpad::PaintAddAppsTile(Canvas& c, const Theme& t, D2D1_RECT_F cell)
{
    const float icon = grid_.iconDip, block = hideLabels_ ? icon : icon + kLabelGap + kLabelH;
    const float cx = (cell.left + cell.right) / 2, top = cell.top + (cell.bottom - cell.top - block) / 2;
    const D2D1_RECT_F ir = D2D1::RectF(cx - icon / 2, top, cx + icon / 2, top + icon);
    const float hv = Hover(c, kAddApps, hoverHit_ == kAddApps);
    c.BeginGroup(1, pressed_ == kAddApps ? 0.92f : 1 + 0.03f * hv, cx, top + icon / 2);
    c.Fill(ir, icon * 0.24f, Alpha(t.hover, 1.2f + 0.6f * hv));
    c.Stroke(ir, icon * 0.24f, Alpha(t.text, 0.14f + 0.10f * hv), 1.f);
    c.Glyph(L"\uE710", ir, icon * 0.34f, hv > 0.3f ? t.text : t.subtext);
    c.EndGroup();
    if (!hideLabels_)
        c.Text(Tr(L"Add apps"), D2D1::RectF(cell.left + 6, ir.bottom + kLabelGap, cell.right - 6, ir.bottom + kLabelGap + kLabelH), kLabel, t.subtext,
               DWRITE_FONT_WEIGHT_NORMAL, 1);
}

// While picking, in the category bar's row: Cancel, what is being chosen, Done.
void Launchpad::PaintPickHeader(Canvas& c, const Theme& t)
{
    const float y = kSearchTop + kSearchH + 12.f;
    auto button = [&](const wchar_t* label, float x, bool fromRight, int id, bool primary) {
        const float bw = std::max(64.f, c.TextWidth(label, 12.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 28.f), left = fromRight ? x - bw : x;
        const D2D1_RECT_F r = D2D1::RectF(left, y, left + bw, y + kPillH);
        hits_.push_back({r, id});
        const float hv = Hover(c, id, hoverHit_ == id);
        if (primary) {
            c.Fill(r, 15.f, Alpha(t.accent, 0.82f + 0.18f * hv));
            c.Text(label, r, 12.5f, D2D1::ColorF(1, 1, 1, 1), DWRITE_FONT_WEIGHT_SEMI_BOLD, 1);
        } else {
            c.Fill(r, 15.f, Alpha(t.hover, 0.9f + 0.6f * hv));
            c.Stroke(r, 15.f, Alpha(t.text, 0.12f + 0.10f * hv), 1.f);
            c.Text(label, r, 12.5f, t.text, DWRITE_FONT_WEIGHT_NORMAL, 1);
        }
        return bw;
    };
    const float cancelW = button(Tr(L"Cancel"), kBarSidePad, false, kPickCancel, false);
    const float doneW = button(Tr(L"Done"), w_ - kBarSidePad, true, kPickDone, true);
    const auto cat = std::ranges::find(layout_.categories, pickCategory_, &LaunchpadCategory::id);
    if (pickCategory_ == kExternalPick && openFolder_.empty() && query_.empty())
        c.Text(pickTitle_, D2D1::RectF(kBarSidePad + cancelW + 12.f, y, w_ - kBarSidePad - doneW - 12.f, y + kPillH), 13.f, t.text,
               DWRITE_FONT_WEIGHT_SEMI_BOLD, 1);
    else if (openFolder_.empty() && query_.empty() && cat != layout_.categories.end())
        c.Text(TrFormat(L"Choose apps for %s", CategoryTitle(*cat).c_str()),
               D2D1::RectF(kBarSidePad + cancelW + 12.f, y, w_ - kBarSidePad - doneW - 12.f, y + kPillH), 13.f, t.text, DWRITE_FONT_WEIGHT_SEMI_BOLD, 1);
}

// While picking: a circle at an app's top right, ticked when picked; a folder shows how many of its apps are.
void Launchpad::PaintPickMark(Canvas& c, const Theme& t, const CatalogApp& app, int index, D2D1_RECT_F icon)
{
    if (!Picking() || index < 0)
        return;
    const float r = std::max(8.f, (icon.right - icon.left) * 0.13f), cx = icon.right - r * 0.45f, cy = icon.top + r * 0.45f;
    if (const auto* folder = FolderApps(app.id)) {
        const auto n = std::ranges::count_if(*folder, [&](const CatalogApp& a) { return picked_.contains(a.id); });
        if (n == 0)
            return;
        const std::wstring count = std::to_wstring(n);
        const float half = std::max(r, c.TextWidth(count, r * 1.1f, DWRITE_FONT_WEIGHT_SEMI_BOLD) / 2 + r * 0.45f);
        const D2D1_RECT_F badge = D2D1::RectF(cx - half, cy - r, cx + half, cy + r);
        c.Fill(badge, r, t.accent);
        c.Text(count, badge, r * 1.1f, D2D1::ColorF(1, 1, 1, 1), DWRITE_FONT_WEIGHT_SEMI_BOLD, 1);
        return;
    }
    const D2D1_RECT_F dot = D2D1::RectF(cx - r, cy - r, cx + r, cy + r);
    c.Fill(D2D1::RectF(dot.left, dot.top + 1, dot.right, dot.bottom + 1), r, D2D1::ColorF(0, 0, 0, 0.18f));
    c.Fill(dot, r, D2D1::ColorF(1, 1, 1, 0.92f));
    c.Stroke(dot, r, D2D1::ColorF(0, 0, 0, 0.28f), 1.25f);
    const float on = Hover(c, -30000 - index, picked_.contains(app.id));
    if (on <= 0.001f)
        return;
    c.BeginGroup(on, 0.6f + 0.4f * on, cx, cy);
    c.Fill(dot, r, t.accent);
    c.Glyph(L"\uE73E", dot, r * 1.05f, D2D1::ColorF(1, 1, 1, 1));
    c.EndGroup();
}

void Launchpad::PaintHoverTip(Canvas& c, const Theme& /*t*/)
{
    if (tipText_.empty() || lifted_ >= 0 || menuOpen_ || closing_ || dragging_ || loading_ || inlineEdit_ != InlineEdit::None ||
        std::fabs(pageShown_ - float(page_)) > 0.01f || OpenAmount(c.now) < 1.f || (revealedMs_ > openedMs_ && (c.now - revealedMs_) < kOpenMs) ||
        (gridRevealMs_ > 0 && (c.now - gridRevealMs_) < kCatRevealMs))
        return;
    constexpr float kTipFontSize = 12.5f;
    const D2D1_RECT_F bounds = D2D1::RectF(12.f, grid_.gridTop, w_ - 12.f, h_ - 12.f);
    const float capH = (c.Caret(L"A", bounds, kTipFontSize, DWRITE_FONT_WEIGHT_NORMAL, 0).bottom - bounds.top) + 8.f;
    const float capW = std::min(std::max(40.f, w_ - 24.f), c.TextWidth(tipText_, kTipFontSize) + 20.f);
    const float left = std::clamp((tipRect_.left + tipRect_.right - capW) * 0.5f, 12.f, std::max(12.f, w_ - 12.f - capW));
    const float top = std::clamp(tipRect_.top, grid_.gridTop, std::max(grid_.gridTop, h_ - 12.f - capH));
    const D2D1_RECT_F cap = D2D1::RectF(left, top, left + capW, top + capH);
    const bool lightTip = c.DarkAt(cap) >= 0.5f;
    const D2D1_COLOR_F back = lightTip ? D2D1::ColorF(0xF7F7FA, 0.97f) : D2D1::ColorF(0x1D1E23, 0.97f);
    const D2D1_COLOR_F edge = lightTip ? D2D1::ColorF(0x000000, 0.14f) : D2D1::ColorF(0xFFFFFF, 0.22f);
    const D2D1_COLOR_F shadow = D2D1::ColorF(0x000000, lightTip ? 0.14f : 0.36f);
    const D2D1_COLOR_F ink = lightTip ? D2D1::ColorF(0x111317, 0.98f) : D2D1::ColorF(0xFFFFFF, 0.98f);
    const float r = capH * 0.5f;
    c.Fill(D2D1::RectF(cap.left, cap.top + 1.5f, cap.right, cap.bottom + 2.5f), r, shadow);
    c.Fill(cap, r, back);
    c.Stroke(cap, r, edge, 1.f);
    const bool halo = c.halo;
    c.halo = false;
    c.Text(tipText_, D2D1::RectF(cap.left + 10.f, cap.top, cap.right - 10.f, cap.bottom), kTipFontSize, ink, DWRITE_FONT_WEIGHT_NORMAL, 1);
    c.halo = halo;
}

} // namespace atrium
