// Bounded LRU caches for Canvas geometries (factory-scoped) and brushes (device-scoped).
#pragma once

#include <d2d1_1.h>
#include <winrt/base.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <span>
#include <utility>
#include <vector>

namespace atrium {

template<class Entry> inline Entry& InsertLru(std::vector<Entry>& entries, size_t maxEntries, Entry entry, uint64_t stamp)
{
    entry.lastUsed = stamp;
    if (entries.size() >= maxEntries) {
        auto victim = std::ranges::min_element(entries, [](const Entry& a, const Entry& b) { return a.lastUsed < b.lastUsed; });
        *victim = std::move(entry);
        return *victim;
    }
    entries.push_back(std::move(entry));
    return entries.back();
}

struct CanvasGeometries {
    struct ArcEntry {
        int sweepTenths = 0;
        winrt::com_ptr<ID2D1PathGeometry> path;
        uint64_t lastUsed = 0;
    };
    struct CrescentEntry {
        int dxQ = 0, dyQ = 0, cutQ = 0;
        winrt::com_ptr<ID2D1PathGeometry> path;
        uint64_t lastUsed = 0;
    };
    struct PolygonEntry {
        std::vector<std::pair<int, int>> pts;
        winrt::com_ptr<ID2D1PathGeometry> path;
        uint64_t lastUsed = 0;
    };

    winrt::com_ptr<ID2D1Factory> factory;
    std::vector<ArcEntry> arcs;
    std::vector<CrescentEntry> crescents;
    std::vector<PolygonEntry> polygons;
    uint64_t stamp = 0;

    void Clear()
    {
        arcs.clear();
        crescents.clear();
        polygons.clear();
        factory = nullptr;
    }

    void SyncFactory(ID2D1Factory* f)
    {
        if (factory.get() == f)
            return;
        Clear();
        factory.copy_from(f);
    }

    ID2D1PathGeometry* Arc(ID2D1Factory* f, float sweepDeg)
    {
        if (!f)
            return nullptr;
        SyncFactory(f);
        const float clamped = std::clamp(sweepDeg, 0.5f, 359.9f);
        const int key = int(std::lround(clamped * 10.f));
        for (auto& e : arcs) {
            if (e.sweepTenths == key) {
                e.lastUsed = ++stamp;
                return e.path.get();
            }
        }
        winrt::com_ptr<ID2D1PathGeometry> path;
        winrt::com_ptr<ID2D1GeometrySink> sink;
        if (FAILED(f->CreatePathGeometry(path.put())) || FAILED(path->Open(sink.put())))
            return nullptr;
        const float sweep = float(key) / 10.f;
        const float rad = sweep * (std::numbers::pi_v<float> / 180.f);
        sink->BeginFigure(D2D1::Point2F(1.f, 0.f), D2D1_FIGURE_BEGIN_HOLLOW);
        sink->AddArc(D2D1::ArcSegment(D2D1::Point2F(std::cos(rad), std::sin(rad)), D2D1::SizeF(1.f, 1.f), 0, D2D1_SWEEP_DIRECTION_CLOCKWISE,
                                      sweep > 180.f ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL));
        sink->EndFigure(D2D1_FIGURE_END_OPEN);
        if (FAILED(sink->Close()))
            return nullptr;
        return InsertLru(arcs, 128, ArcEntry{key, std::move(path), 0}, ++stamp).path.get();
    }

    ID2D1PathGeometry* Crescent(ID2D1Factory* f, float dxRatio, float dyRatio, float cutRatio)
    {
        if (!f || cutRatio <= 0.f)
            return nullptr;
        SyncFactory(f);
        const int dxQ = int(std::lround(dxRatio * 1024.f));
        const int dyQ = int(std::lround(dyRatio * 1024.f));
        const int cutQ = int(std::lround(cutRatio * 1024.f));
        for (auto& e : crescents) {
            if (e.dxQ == dxQ && e.dyQ == dyQ && e.cutQ == cutQ) {
                e.lastUsed = ++stamp;
                return e.path.get();
            }
        }
        winrt::com_ptr<ID2D1EllipseGeometry> disc, bite;
        winrt::com_ptr<ID2D1PathGeometry> path;
        winrt::com_ptr<ID2D1GeometrySink> sink;
        if (FAILED(f->CreateEllipseGeometry(D2D1::Ellipse(D2D1::Point2F(0.f, 0.f), 1.f, 1.f), disc.put())) ||
            FAILED(f->CreateEllipseGeometry(D2D1::Ellipse(D2D1::Point2F(float(dxQ) / 1024.f, float(dyQ) / 1024.f), float(cutQ) / 1024.f, float(cutQ) / 1024.f),
                                            bite.put())) ||
            FAILED(f->CreatePathGeometry(path.put())) || FAILED(path->Open(sink.put())) ||
            FAILED(disc->CombineWithGeometry(bite.get(), D2D1_COMBINE_MODE_EXCLUDE, nullptr, sink.get())) || FAILED(sink->Close()))
            return nullptr;
        return InsertLru(crescents, 16, CrescentEntry{dxQ, dyQ, cutQ, std::move(path), 0}, ++stamp).path.get();
    }

    ID2D1PathGeometry* Polygon(ID2D1Factory* f, std::span<const D2D1_POINT_2F> points, float scale)
    {
        if (!f || points.size() < 3 || points.size() > 64)
            return nullptr;
        SyncFactory(f);
        std::vector<std::pair<int, int>> key;
        key.reserve(points.size());
        for (const auto& p : points)
            key.emplace_back(int(std::lround(p.x * scale * 4.f)), int(std::lround(p.y * scale * 4.f)));
        for (auto& e : polygons) {
            if (e.pts == key) {
                e.lastUsed = ++stamp;
                return e.path.get();
            }
        }
        winrt::com_ptr<ID2D1PathGeometry> path;
        winrt::com_ptr<ID2D1GeometrySink> sink;
        if (FAILED(f->CreatePathGeometry(path.put())) || FAILED(path->Open(sink.put())))
            return nullptr;
        sink->BeginFigure(D2D1::Point2F(float(key[0].first) / 4.f, float(key[0].second) / 4.f), D2D1_FIGURE_BEGIN_FILLED);
        for (size_t i = 1; i < key.size(); ++i)
            sink->AddLine(D2D1::Point2F(float(key[i].first) / 4.f, float(key[i].second) / 4.f));
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        if (FAILED(sink->Close()))
            return nullptr;
        return InsertLru(polygons, 32, PolygonEntry{std::move(key), std::move(path), 0}, ++stamp).path.get();
    }
};

struct CanvasBrushes {
    struct LinearEntry {
        D2D1_COLOR_F a{}, b{};
        winrt::com_ptr<ID2D1LinearGradientBrush> brush;
        uint64_t lastUsed = 0;
    };
    struct RippleEntry {
        float r = 0, g = 0, b = 0;
        winrt::com_ptr<ID2D1RadialGradientBrush> brush;
        uint64_t lastUsed = 0;
    };

    winrt::com_ptr<ID2D1BitmapBrush> circleBrush;
    std::vector<LinearEntry> linearGradients;
    std::vector<RippleEntry> rippleBrushes;
    uint64_t stamp = 0;

    void Clear()
    {
        circleBrush = nullptr;
        linearGradients.clear();
        rippleBrushes.clear();
    }

    static bool SameColor(const D2D1_COLOR_F& x, const D2D1_COLOR_F& y) { return x.r == y.r && x.g == y.g && x.b == y.b && x.a == y.a; }

    ID2D1LinearGradientBrush* LinearGradient(ID2D1DeviceContext* d2d, D2D1_COLOR_F a, D2D1_COLOR_F b)
    {
        if (!d2d)
            return nullptr;
        for (auto& e : linearGradients) {
            if (SameColor(e.a, a) && SameColor(e.b, b)) {
                e.lastUsed = ++stamp;
                return e.brush.get();
            }
        }
        D2D1_GRADIENT_STOP stops[] = {{0.f, a}, {1.f, b}};
        winrt::com_ptr<ID2D1GradientStopCollection> collection;
        winrt::com_ptr<ID2D1LinearGradientBrush> brush;
        if (FAILED(d2d->CreateGradientStopCollection(stops, 2, collection.put())) ||
            FAILED(d2d->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({}, {}), collection.get(), brush.put())))
            return nullptr;
        return InsertLru(linearGradients, 32, LinearEntry{a, b, std::move(brush), 0}, ++stamp).brush.get();
    }

    ID2D1RadialGradientBrush* RippleBrush(ID2D1DeviceContext* d2d, float r, float g, float b)
    {
        if (!d2d)
            return nullptr;
        for (auto& e : rippleBrushes) {
            if (e.r == r && e.g == g && e.b == b) {
                e.lastUsed = ++stamp;
                return e.brush.get();
            }
        }
        D2D1_GRADIENT_STOP stops[] = {{0.f, D2D1::ColorF(r, g, b, 0.55f)}, {0.75f, D2D1::ColorF(r, g, b, 1.f)}, {1.f, D2D1::ColorF(r, g, b, 0.f)}};
        winrt::com_ptr<ID2D1GradientStopCollection> collection;
        winrt::com_ptr<ID2D1RadialGradientBrush> brush;
        if (FAILED(d2d->CreateGradientStopCollection(stops, 3, collection.put())) ||
            FAILED(d2d->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties({}, {}, 1.f, 1.f), collection.get(), brush.put())))
            return nullptr;
        return InsertLru(rippleBrushes, 8, RippleEntry{r, g, b, std::move(brush), 0}, ++stamp).brush.get();
    }
};

} // namespace atrium
