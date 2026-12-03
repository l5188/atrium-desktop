// Headless WARP coverage for the Canvas geometry/brush caches and the UI text caches.
#include "render/bar_extras_painter.h"
#include "render/round_stroke.h"
#include "render/ui_font.h"
#include "ui/canvas_cache.h"

#include <d3d11.h>
#include <dxgi1_2.h>
#include <gtest/gtest.h>

using namespace atrium;

namespace {

// A WARP device, its D2D context and a small target: enough to make real
// resources without a desktop, a window or a GPU.
struct WarpDevice {
    winrt::com_ptr<ID3D11Device> d3d;
    winrt::com_ptr<IDXGIDevice> dxgi;
    winrt::com_ptr<ID2D1Factory1> factory;
    winrt::com_ptr<ID2D1Device> d2dDevice;
    winrt::com_ptr<ID2D1DeviceContext> d2d;
    winrt::com_ptr<IDWriteFactory> dwrite;
    winrt::com_ptr<ID2D1Bitmap1> target;

    WarpDevice() = default;
    WarpDevice(const WarpDevice&) = delete;
    WarpDevice& operator=(const WarpDevice&) = delete;

    ~WarpDevice()
    {
        if (d2d)
            d2d->SetTarget(nullptr);
        target = nullptr;
    }

    bool Create()
    {
        const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
        if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, 2, D3D11_SDK_VERSION, d3d.put(), nullptr,
                                     nullptr)))
            return false;
        if (!d3d.try_as(dxgi) || FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory.put())) ||
            FAILED(factory->CreateDevice(dxgi.get(), d2dDevice.put())) || FAILED(d2dDevice->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, d2d.put())) ||
            FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(dwrite.put()))))
            return false;
        const D2D1_BITMAP_PROPERTIES1 props =
            D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
        if (FAILED(d2d->CreateBitmap(D2D1::SizeU(256, 64), nullptr, 0, &props, target.put())))
            return false;
        d2d->SetTarget(target.get());
        return true;
    }
};

// Skips (rather than fails) where WARP or D2D cannot be had at all.

TEST(RenderCacheTest, ArcGeometryIsCachedAndBounded)
{
    WarpDevice warp;
    if (!warp.Create())
        GTEST_SKIP() << "WARP D3D11/D2D device unavailable";
    CanvasGeometries geo;
    ID2D1PathGeometry* a1 = geo.Arc(warp.factory.get(), 270.f);
    ID2D1PathGeometry* a2 = geo.Arc(warp.factory.get(), 270.f);
    ASSERT_NE(a1, nullptr);
    EXPECT_EQ(a1, a2) << "a repeated sweep angle reuses its geometry";

    for (int i = 0; i < 140; ++i)
        EXPECT_NE(geo.Arc(warp.factory.get(), 10.f + float(i)), nullptr) << "the cache stays valid while evicting";
    EXPECT_LE(geo.arcs.size(), 128u) << "the arc cache stays within its entry budget";

    EXPECT_EQ(geo.Arc(nullptr, 90.f), nullptr) << "no factory, no geometry";
}

TEST(RenderCacheTest, CrescentGeometryIsCachedAndBounded)
{
    WarpDevice warp;
    if (!warp.Create())
        GTEST_SKIP() << "WARP D3D11/D2D device unavailable";
    CanvasGeometries geo;
    ID2D1PathGeometry* c1 = geo.Crescent(warp.factory.get(), 0.56f, -0.4f, 0.83f);
    ID2D1PathGeometry* c2 = geo.Crescent(warp.factory.get(), 0.56f, -0.4f, 0.83f);
    ASSERT_NE(c1, nullptr);
    EXPECT_EQ(c1, c2) << "matching ratios reuse one geometry";

    for (int i = 0; i < 20; ++i)
        EXPECT_NE(geo.Crescent(warp.factory.get(), 0.2f + float(i) * 0.02f, -0.3f, 0.8f), nullptr) << "the cache stays valid under eviction";
    EXPECT_LE(geo.crescents.size(), 16u) << "the crescent cache stays within its entry budget";

    EXPECT_EQ(geo.Crescent(warp.factory.get(), 0.5f, 0.f, 0.f), nullptr) << "a crescent needs a bite";
}

TEST(RenderCacheTest, PolygonGeometryIsCachedAndBounded)
{
    WarpDevice warp;
    if (!warp.Create())
        GTEST_SKIP() << "WARP D3D11/D2D device unavailable";
    CanvasGeometries geo;
    const D2D1_POINT_2F tri[] = {{0.f, 0.f}, {12.f, 6.f}, {0.f, 12.f}};
    ID2D1PathGeometry* p1 = geo.Polygon(warp.factory.get(), tri, 1.5f);
    ID2D1PathGeometry* p2 = geo.Polygon(warp.factory.get(), tri, 1.5f);
    ASSERT_NE(p1, nullptr);
    EXPECT_EQ(p1, p2) << "matching scaled points reuse one geometry";

    for (int i = 0; i < 40; ++i) {
        const D2D1_POINT_2F shifted[] = {{float(i), 0.f}, {float(i) + 10.f, 5.f}, {float(i), 10.f}};
        EXPECT_NE(geo.Polygon(warp.factory.get(), shifted, 1.f), nullptr) << "the cache stays valid under eviction";
    }
    EXPECT_LE(geo.polygons.size(), 32u) << "the polygon cache stays within its entry budget";
    EXPECT_EQ(geo.Polygon(warp.factory.get(), std::span<const D2D1_POINT_2F>(tri, 2), 1.f), nullptr) << "a polygon needs three points";
}

TEST(RenderCacheTest, BrushesAreCachedByColorAndReleasedOnClear)
{
    WarpDevice warp;
    if (!warp.Create())
        GTEST_SKIP() << "WARP D3D11/D2D device unavailable";
    CanvasBrushes brushes;
    ID2D1LinearGradientBrush* lg1 = brushes.LinearGradient(warp.d2d.get(), D2D1::ColorF(0x112233), D2D1::ColorF(0x445566));
    ID2D1LinearGradientBrush* lg2 = brushes.LinearGradient(warp.d2d.get(), D2D1::ColorF(0x112233), D2D1::ColorF(0x445566));
    ASSERT_NE(lg1, nullptr);
    EXPECT_EQ(lg1, lg2) << "identical stops reuse one brush";

    ID2D1RadialGradientBrush* rb1 = brushes.RippleBrush(warp.d2d.get(), 1.f, 1.f, 1.f);
    ID2D1RadialGradientBrush* rb2 = brushes.RippleBrush(warp.d2d.get(), 1.f, 1.f, 1.f);
    ASSERT_NE(rb1, nullptr);
    EXPECT_EQ(rb1, rb2) << "the ripple brush is cached by RGB";

    for (int i = 0; i < 40; ++i)
        EXPECT_NE(brushes.LinearGradient(warp.d2d.get(), D2D1::ColorF(float(i) / 40.f, 0.f, 0.f), D2D1::ColorF(0.f, 0.f, 1.f)), nullptr)
            << "stays valid under eviction";
    EXPECT_LE(brushes.linearGradients.size(), 32u) << "the linear cache stays within its entry budget";

    brushes.Clear();
    EXPECT_TRUE(brushes.linearGradients.empty());
    EXPECT_TRUE(brushes.rippleBrushes.empty());
    EXPECT_FALSE(brushes.circleBrush);
}

TEST(RenderCacheTest, TextLayoutAndFormatAreCached)
{
    WarpDevice warp;
    if (!warp.Create())
        GTEST_SKIP() << "WARP D3D11/D2D device unavailable";
    winrt::com_ptr<IDWriteTextFormat> format;
    ASSERT_TRUE(SUCCEEDED(UiTextFormat(warp.dwrite.get(), 16.f, DWRITE_FONT_WEIGHT_SEMI_BOLD, format.put())));

    winrt::com_ptr<IDWriteTextLayout> l1, l2;
    ASSERT_TRUE(SUCCEEDED(UiTextLayout(warp.dwrite.get(), L"12:34:56", format.get(), 200.f, 40.f, l1.put())));
    ASSERT_TRUE(SUCCEEDED(UiTextLayout(warp.dwrite.get(), L"12:34:56", format.get(), 200.f, 40.f, l2.put())));
    EXPECT_EQ(l1.get(), l2.get()) << "identical text, format and size reuse one layout";

    winrt::com_ptr<IDWriteTextLayout> other;
    ASSERT_TRUE(SUCCEEDED(UiTextLayout(warp.dwrite.get(), L"12:34:56", format.get(), 180.f, 40.f, other.put())));
    EXPECT_NE(l1.get(), other.get()) << "a different width is a different layout";

    for (int i = 0; i < 220; ++i) {
        winrt::com_ptr<IDWriteTextLayout> churn;
        EXPECT_TRUE(SUCCEEDED(UiTextLayout(warp.dwrite.get(), L"item-" + std::to_wstring(i), format.get(), 200.f, 40.f, churn.put())))
            << "the cache stays valid under churn";
    }
    EXPECT_GT(MeasureUiText(warp.dwrite.get(), L"99+", 14.f, DWRITE_FONT_WEIGHT_SEMI_BOLD), 0.f);
}

TEST(RenderCacheTest, ExtrasPainterDrawsCachedGeometryAtShiftedPositions)
{
    WarpDevice warp;
    if (!warp.Create())
        GTEST_SKIP() << "WARP D3D11/D2D device unavailable";
    winrt::com_ptr<ID2D1DeviceContext2> dc2;
    ASSERT_EQ(warp.d2d->QueryInterface(IID_PPV_ARGS(dc2.put())), S_OK) << "the WARP context is a device context 2";
    winrt::com_ptr<ID2D1SolidColorBrush> brush;
    ASSERT_TRUE(SUCCEEDED(warp.d2d->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 1), brush.put())));

    BarExtrasPainter extras;
    const MusicBars bars;
    warp.d2d->BeginDraw();
    for (int step = 0; step < 3; ++step) {
        const float x = float(step * 12);
        EXPECT_TRUE(extras.Draw(L"#start", dc2.get(), D2D1::RectF(x, 0, x + 32, 32), brush.get(), D2D1::ColorF(1, 1, 1, 1), 1.f, bars));
        EXPECT_TRUE(extras.Draw(L"#launchpad", dc2.get(), D2D1::RectF(x + 40, 0, x + 72, 32), brush.get(), D2D1::ColorF(1, 1, 1, 1), 1.f, bars));
        EXPECT_TRUE(extras.Draw(L"#stacks", dc2.get(), D2D1::RectF(x + 80, 0, x + 112, 32), brush.get(), D2D1::ColorF(1, 1, 1, 1), 1.f, bars));
    }
    EXPECT_TRUE(SUCCEEDED(warp.d2d->EndDraw())) << "cached geometry and text draw cleanly";
}

// RoundStroke keeps one factory per thread until another replaces it: a new
// factory must drop the old one rather than pin the previous device.
TEST(RenderCacheTest, RoundStrokeReleasesThePreviousFactory)
{
    winrt::com_ptr<ID3D11Device> d3d;
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, 2, D3D11_SDK_VERSION, d3d.put(), nullptr,
                                 nullptr)))
        GTEST_SKIP() << "WARP D3D11 device unavailable";
    winrt::com_ptr<IDXGIDevice> dxgi;
    if (!d3d.try_as(dxgi))
        GTEST_SKIP() << "the WARP device has no DXGI surface";
    winrt::com_ptr<ID2D1Factory1> factory;
    winrt::com_ptr<ID2D1Device> device;
    winrt::com_ptr<ID2D1DeviceContext> d2d;
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory.put())) || FAILED(factory->CreateDevice(dxgi.get(), device.put())) ||
        FAILED(device->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, d2d.put())))
        GTEST_SKIP() << "D2D device creation unavailable";
    EXPECT_NE(RoundStroke(d2d.get()), nullptr) << "the first factory makes the round stroke";
    d2d = nullptr;
    device = nullptr;

    winrt::com_ptr<ID2D1Factory1> otherFactory;
    winrt::com_ptr<ID2D1Device> otherDevice;
    winrt::com_ptr<ID2D1DeviceContext> otherD2d;
    if (SUCCEEDED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, otherFactory.put())) &&
        SUCCEEDED(otherFactory->CreateDevice(dxgi.get(), otherDevice.put())) &&
        SUCCEEDED(otherDevice->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, otherD2d.put())))
        EXPECT_NE(RoundStroke(otherD2d.get()), nullptr) << "a new factory replaces the stroke";
    otherD2d = nullptr;
    otherDevice = nullptr;
    otherFactory = nullptr;

    factory->AddRef();
    EXPECT_EQ(factory->Release(), 1u) << "no leaked COM reference keeps the previous D2D factory alive";
}

} // namespace
