#include "ui/glass_renderer.hpp"
#include "ui/theme.hpp"
#include "common/logger.hpp"

#include <algorithm>
#include <cmath>

namespace videsk::ui {

GlassRenderer::~GlassRenderer() {
    Shutdown();
}

bool GlassRenderer::Initialize(HWND hwnd, D3DVideoDevice& d3d, uint32_t physW, uint32_t physH, float dpiScale) {
    Shutdown();
    hwnd_ = hwnd;
    d3d_ = &d3d;
    dpiScale_ = std::max(1.0f, dpiScale);
    physW_ = std::max<uint32_t>(1, physW);
    physH_ = std::max<uint32_t>(1, physH);
    logicalW_ = static_cast<float>(physW_) / dpiScale_;
    logicalH_ = static_cast<float>(physH_) / dpiScale_;

    HMODULE d2dMod = LoadLibraryW(L"d2d1.dll");
    using D2D1CreateFactoryFn = HRESULT(WINAPI*)(D2D1_FACTORY_TYPE, REFIID, const D2D1_FACTORY_OPTIONS*, void**);
    auto createD2D1 = d2dMod
        ? reinterpret_cast<D2D1CreateFactoryFn>(reinterpret_cast<void*>(GetProcAddress(d2dMod, "D2D1CreateFactory")))
        : nullptr;
    D2D1_FACTORY_OPTIONS opts{};
    if (!createD2D1 || FAILED(createD2D1(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory3), &opts,
                                         reinterpret_cast<void**>(d2dFactory_.GetAddressOf()))) || !d2dFactory_) {
        LogError("D2D1CreateFactory failed");
        return false;
    }

    if (FAILED(d2dFactory_->CreateDevice(d3d.DxgiDevice(), &d2dDevice_)) || !d2dDevice_) {
        LogError("ID2D1Factory3::CreateDevice failed");
        return false;
    }

    if (FAILED(d2dDevice_->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &d2dCtx_)) || !d2dCtx_) {
        LogError("ID2D1Device2::CreateDeviceContext failed");
        return false;
    }
    d2dCtx_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    d2dCtx_->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 1), &scratchBrush_);

    HMODULE dwMod = LoadLibraryW(L"dwrite.dll");
    using DWriteCreateFactoryFn = HRESULT(WINAPI*)(DWRITE_FACTORY_TYPE, REFIID, IUnknown**);
    auto createDWrite = dwMod
        ? reinterpret_cast<DWriteCreateFactoryFn>(reinterpret_cast<void*>(GetProcAddress(dwMod, "DWriteCreateFactory")))
        : nullptr;
    if (!createDWrite || FAILED(createDWrite(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                             reinterpret_cast<IUnknown**>(dwriteFactory_.GetAddressOf())))) {
        LogError("DWriteCreateFactory failed");
        return false;
    }

    dcompDevice_ = d3d.DCompDevice();
    if (!dcompDevice_) {
        if (FAILED(DCompositionCreateDevice(d3d.DxgiDevice(), IID_PPV_ARGS(&dcompDevice_))) || !dcompDevice_) {
            LogError("DCompositionCreateDevice failed in GlassRenderer");
            return false;
        }
    }

    if (FAILED(dcompDevice_->CreateTargetForHwnd(hwnd_, TRUE, &dcompTarget_)) ||
        FAILED(dcompDevice_->CreateVisual(&rootVisual_)) ||
        FAILED(dcompDevice_->CreateVisual(&uiVisual_)) ||
        FAILED(dcompDevice_->CreateVisual(&previewVisual_)) ||
        FAILED(dcompDevice_->CreateRectangleClip(&previewClip_))) {
        LogError("Failed to create DirectComposition visual tree");
        return false;
    }

    if (!CreateSwapChainResources(physW_, physH_)) {
        return false;
    }

    uiVisual_->SetContent(swapChain_.Get());
    rootVisual_->AddVisual(uiVisual_.Get(), FALSE, nullptr);
    dcompTarget_->SetRoot(rootVisual_.Get());
    dcompDevice_->Commit();
    return true;
}

void GlassRenderer::Shutdown() {
    ReleaseSwapChainResources();
    if (rootVisual_) {
        rootVisual_->RemoveAllVisuals();
    }
    if (dcompTarget_) {
        dcompTarget_->SetRoot(nullptr);
    }
    previewClip_.Reset();
    previewVisual_.Reset();
    uiVisual_.Reset();
    rootVisual_.Reset();
    dcompTarget_.Reset();
    dcompDevice_.Reset();
    scratchBrush_.Reset();
    dwriteFactory_.Reset();
    d2dCtx_.Reset();
    d2dDevice_.Reset();
    d2dFactory_.Reset();
    previewAttached_ = false;
    d3d_ = nullptr;
    hwnd_ = nullptr;
}

bool GlassRenderer::CreateSwapChainResources(uint32_t physW, uint32_t physH) {
    if (!d3d_ || !d3d_->DxgiFactory() || !d2dCtx_) return false;

    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width = physW;
    desc.Height = physH;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 2;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    desc.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;

    if (FAILED(d3d_->DxgiFactory()->CreateSwapChainForComposition(
            d3d_->Device(), &desc, nullptr, &swapChain_)) || !swapChain_) {
        return false;
    }

    ComPtr<IDXGISurface> surface;
    if (FAILED(swapChain_->GetBuffer(0, IID_PPV_ARGS(&surface))) || !surface) {
        return false;
    }

    const float dpi = 96.0f * dpiScale_;
    D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        dpi, dpi);

    if (FAILED(d2dCtx_->CreateBitmapFromDxgiSurface(surface.Get(), &props, &targetBitmap_)) || !targetBitmap_) {
        return false;
    }
    d2dCtx_->SetDpi(dpi, dpi);
    d2dCtx_->SetTarget(targetBitmap_.Get());
    return true;
}

void GlassRenderer::ReleaseSwapChainResources() {
    if (d2dCtx_) {
        d2dCtx_->SetTarget(nullptr);
    }
    targetBitmap_.Reset();
    if (uiVisual_) {
        uiVisual_->SetContent(nullptr);
    }
    swapChain_.Reset();
}

bool GlassRenderer::Resize(uint32_t physW, uint32_t physH, float dpiScale) {
    if (!swapChain_ || !d2dCtx_) return false;
    dpiScale_ = std::max(1.0f, dpiScale);
    physW_ = std::max<uint32_t>(1, physW);
    physH_ = std::max<uint32_t>(1, physH);
    logicalW_ = static_cast<float>(physW_) / dpiScale_;
    logicalH_ = static_cast<float>(physH_) / dpiScale_;

    d2dCtx_->SetTarget(nullptr);
    targetBitmap_.Reset();

    HRESULT hr = swapChain_->ResizeBuffers(2, physW_, physH_, DXGI_FORMAT_B8G8R8A8_UNORM, 0);
    if (FAILED(hr)) {
        ReleaseSwapChainResources();
        if (!CreateSwapChainResources(physW_, physH_)) return false;
        uiVisual_->SetContent(swapChain_.Get());
        dcompDevice_->Commit();
        return true;
    }

    ComPtr<IDXGISurface> surface;
    if (FAILED(swapChain_->GetBuffer(0, IID_PPV_ARGS(&surface))) || !surface) {
        return false;
    }

    const float dpi = 96.0f * dpiScale_;
    D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        dpi, dpi);

    if (FAILED(d2dCtx_->CreateBitmapFromDxgiSurface(surface.Get(), &props, &targetBitmap_))) {
        return false;
    }
    d2dCtx_->SetDpi(dpi, dpi);
    d2dCtx_->SetTarget(targetBitmap_.Get());
    dcompDevice_->Commit();
    return true;
}

bool GlassRenderer::BeginDraw() {
    if (!d2dCtx_ || !targetBitmap_) return false;
    d2dCtx_->BeginDraw();
    d2dCtx_->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));

    // Translucent dark-glass base veil over Windows 11 Acrylic backdrop
    const D2D1_RECT_F full = D2D1::RectF(0.0f, 0.0f, logicalW_, logicalH_);
    d2dCtx_->FillRectangle(full, Brush(theme::kWindowTint).Get());

    // Subtle top ambient sheen
    ComPtr<ID2D1LinearGradientBrush> sheen;
    ComPtr<ID2D1GradientStopCollection> stops;
    D2D1_GRADIENT_STOP gs[2] = {
        {0.0f, theme::Rgba(1.0f, 1.0f, 1.0f, 0.055f)},
        {1.0f, theme::Rgba(1.0f, 1.0f, 1.0f, 0.0f)}
    };
    if (SUCCEEDED(d2dCtx_->CreateGradientStopCollection(gs, 2, &stops))) {
        D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES lp = D2D1::LinearGradientBrushProperties(
            D2D1::Point2F(0.0f, 0.0f), D2D1::Point2F(0.0f, 140.0f));
        if (SUCCEEDED(d2dCtx_->CreateLinearGradientBrush(lp, stops.Get(), &sheen))) {
            d2dCtx_->FillRectangle(D2D1::RectF(0, 0, logicalW_, 140.0f), sheen.Get());
        }
    }
    return true;
}

bool GlassRenderer::EndDraw() {
    if (!d2dCtx_ || !swapChain_) return false;
    HRESULT hr = d2dCtx_->EndDraw();
    if (hr == static_cast<HRESULT>(D2DERR_RECREATE_TARGET)) {
        return false;
    }
    swapChain_->Present(1, 0);
    if (dcompDevice_) dcompDevice_->Commit();
    return true;
}

void GlassRenderer::SetPreviewRect(const D2D1_RECT_F& dipRect, float radiusDip, bool visible) {
    if (!dcompDevice_ || !rootVisual_ || !previewVisual_ || !previewClip_) return;
    if (!visible) {
        if (previewAttached_) {
            rootVisual_->RemoveVisual(previewVisual_.Get());
            previewAttached_ = false;
            dcompDevice_->Commit();
        }
        return;
    }

    const float pxLeft = std::round(dipRect.left * dpiScale_);
    const float pxTop = std::round(dipRect.top * dpiScale_);
    const float pxRight = std::round(dipRect.right * dpiScale_);
    const float pxBottom = std::round(dipRect.bottom * dpiScale_);
    const float pxRadius = radiusDip * dpiScale_;

    previewVisual_->SetOffsetX(pxLeft);
    previewVisual_->SetOffsetY(pxTop);

    const float w = std::max(1.0f, pxRight - pxLeft);
    const float h = std::max(1.0f, pxBottom - pxTop);
    previewClip_->SetLeft(0.0f);
    previewClip_->SetTop(0.0f);
    previewClip_->SetRight(w);
    previewClip_->SetBottom(h);
    previewClip_->SetTopLeftRadiusX(pxRadius);
    previewClip_->SetTopLeftRadiusY(pxRadius);
    previewClip_->SetTopRightRadiusX(pxRadius);
    previewClip_->SetTopRightRadiusY(pxRadius);
    previewClip_->SetBottomLeftRadiusX(pxRadius);
    previewClip_->SetBottomLeftRadiusY(pxRadius);
    previewClip_->SetBottomRightRadiusX(pxRadius);
    previewClip_->SetBottomRightRadiusY(pxRadius);
    previewVisual_->SetClip(previewClip_.Get());

    if (!previewAttached_) {
        // Place preview visual ABOVE UI glass background (or below overlay pill: wait - if preview is BELOW uiVisual_,
        // then uiVisual_'s background must have a punched transparent hole! Better: place previewVisual_ ABOVE uiVisual_
        // for the video region, OR punch a hole in uiVisual_? Wait: we want the frosted bottom info pill to float OVER the video!
        // If we punch a rounded clear hole inside uiVisual_ at the preview rect AND draw the glass border/pill on uiVisual_
        // AFTER placing previewVisual_ BELOW uiVisual_, then the frosted overlay pill naturally floats over the video!)
        rootVisual_->AddVisual(previewVisual_.Get(), FALSE, uiVisual_.Get());
        previewAttached_ = true;
    }
    dcompDevice_->Commit();
}

ComPtr<ID2D1SolidColorBrush> GlassRenderer::Brush(const D2D1_COLOR_F& c) {
    scratchBrush_->SetColor(c);
    return scratchBrush_;
}

void GlassRenderer::DrawGlassPanel(
    const D2D1_RECT_F& rect,
    float radius,
    const D2D1_COLOR_F& fill,
    const D2D1_COLOR_F& border,
    bool specularTop)
{
    const D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(rect, radius, radius);
    d2dCtx_->FillRoundedRectangle(rr, Brush(fill).Get());

    if (specularTop) {
        ComPtr<ID2D1LinearGradientBrush> grad;
        ComPtr<ID2D1GradientStopCollection> stops;
        D2D1_GRADIENT_STOP gs[2] = {
            {0.0f, theme::kSpecularTop},
            {0.25f, theme::kSpecularBottom}
        };
        if (SUCCEEDED(d2dCtx_->CreateGradientStopCollection(gs, 2, &stops))) {
            D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES lp = D2D1::LinearGradientBrushProperties(
                D2D1::Point2F(rect.left, rect.top), D2D1::Point2F(rect.left, rect.bottom));
            if (SUCCEEDED(d2dCtx_->CreateLinearGradientBrush(lp, stops.Get(), &grad))) {
                d2dCtx_->DrawRoundedRectangle(
                    D2D1::RoundedRect(
                        D2D1::RectF(rect.left + 0.5f, rect.top + 0.5f, rect.right - 0.5f, rect.bottom - 0.5f),
                        std::max(0.0f, radius - 0.5f), std::max(0.0f, radius - 0.5f)),
                    grad.Get(), 1.0f);
            }
        }
    }

    d2dCtx_->DrawRoundedRectangle(
        D2D1::RoundedRect(
            D2D1::RectF(rect.left + 0.5f, rect.top + 0.5f, rect.right - 0.5f, rect.bottom - 0.5f),
            std::max(0.0f, radius - 0.5f), std::max(0.0f, radius - 0.5f)),
        Brush(border).Get(), 1.0f);
}

void GlassRenderer::DrawRoundedFill(const D2D1_RECT_F& rect, float radius, const D2D1_COLOR_F& fill) {
    d2dCtx_->FillRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), Brush(fill).Get());
}

void GlassRenderer::PunchTransparentHole(const D2D1_RECT_F& rect, float radius) {
    d2dCtx_->SetPrimitiveBlend(D2D1_PRIMITIVE_BLEND_COPY);
    d2dCtx_->FillRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), Brush(D2D1::ColorF(0, 0, 0, 0)).Get());
    d2dCtx_->SetPrimitiveBlend(D2D1_PRIMITIVE_BLEND_SOURCE_OVER);
}

void GlassRenderer::DrawRoundedStroke(const D2D1_RECT_F& rect, float radius, const D2D1_COLOR_F& stroke, float width) {
    d2dCtx_->DrawRoundedRectangle(
        D2D1::RoundedRect(
            D2D1::RectF(rect.left + 0.5f, rect.top + 0.5f, rect.right - 0.5f, rect.bottom - 0.5f),
            std::max(0.0f, radius - 0.5f), std::max(0.0f, radius - 0.5f)),
        Brush(stroke).Get(), width);
}

void GlassRenderer::DrawCircleFill(D2D1_POINT_2F center, float radius, const D2D1_COLOR_F& fill) {
    d2dCtx_->FillEllipse(D2D1::Ellipse(center, radius, radius), Brush(fill).Get());
}

void GlassRenderer::DrawText(
    const std::wstring& text,
    const D2D1_RECT_F& rect,
    float fontSize,
    DWRITE_FONT_WEIGHT weight,
    const D2D1_COLOR_F& color,
    DWRITE_TEXT_ALIGNMENT hAlign,
    DWRITE_PARAGRAPH_ALIGNMENT vAlign,
    bool trimEllipsis)
{
    if (!dwriteFactory_ || !d2dCtx_ || text.empty()) return;

    const wchar_t* family = (fontSize >= 17.0f) ? L"Segoe UI Variable Display" : L"Segoe UI Variable Text";
    ComPtr<IDWriteTextFormat> fmt;
    if (FAILED(dwriteFactory_->CreateTextFormat(
            family, nullptr, weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
            fontSize, L"en-us", &fmt)) || !fmt) {
        dwriteFactory_->CreateTextFormat(
            L"Segoe UI", nullptr, weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
            fontSize, L"en-us", &fmt);
    }
    if (!fmt) return;

    fmt->SetTextAlignment(hAlign);
    fmt->SetParagraphAlignment(vAlign);
    fmt->SetWordWrapping(trimEllipsis ? DWRITE_WORD_WRAPPING_NO_WRAP : DWRITE_WORD_WRAPPING_WRAP);

    if (trimEllipsis) {
        ComPtr<IDWriteInlineObject> trimSign;
        if (SUCCEEDED(dwriteFactory_->CreateEllipsisTrimmingSign(fmt.Get(), &trimSign))) {
            DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
            fmt->SetTrimming(&trim, trimSign.Get());
        }
    }

    d2dCtx_->DrawText(text.c_str(), static_cast<UINT32>(text.size()), fmt.Get(), rect, Brush(color).Get());
}

float GlassRenderer::MeasureTextWidth(const std::wstring& text, float fontSize, DWRITE_FONT_WEIGHT weight) {
    if (!dwriteFactory_ || text.empty()) return 0.0f;
    ComPtr<IDWriteTextFormat> fmt;
    dwriteFactory_->CreateTextFormat(
        L"Segoe UI Variable Text", nullptr, weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
        fontSize, L"en-us", &fmt);
    if (!fmt) return 0.0f;

    ComPtr<IDWriteTextLayout> layout;
    if (FAILED(dwriteFactory_->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()), fmt.Get(), 2000.0f, 100.0f, &layout)) || !layout) {
        return 0.0f;
    }
    DWRITE_TEXT_METRICS tm{};
    layout->GetMetrics(&tm);
    return tm.widthIncludingTrailingWhitespace;
}

void GlassRenderer::PushClip(const D2D1_RECT_F& rect) {
    if (d2dCtx_) d2dCtx_->PushAxisAlignedClip(rect, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
}

void GlassRenderer::PopClip() {
    if (d2dCtx_) d2dCtx_->PopAxisAlignedClip();
}

void GlassRenderer::DrawIcon(IconKind kind, D2D1_POINT_2F c, float size, const D2D1_COLOR_F& color, float strokeWidth) {
    if (!d2dCtx_ || !d2dFactory_) return;
    auto b = Brush(color);
    const float h = size * 0.5f;

    ComPtr<ID2D1StrokeStyle> strokeStyle;
    D2D1_STROKE_STYLE_PROPERTIES sp = D2D1::StrokeStyleProperties(
        D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND);
    d2dFactory_->CreateStrokeStyle(sp, nullptr, 0, &strokeStyle);

    switch (kind) {
        case IconKind::VideskMark: {
            D2D1_ROUNDED_RECT outer = D2D1::RoundedRect(
                D2D1::RectF(c.x - h, c.y - h, c.x + h, c.y + h), size * 0.28f, size * 0.28f);
            d2dCtx_->DrawRoundedRectangle(outer, b.Get(), 1.35f);
            ComPtr<ID2D1PathGeometry> tri;
            if (SUCCEEDED(d2dFactory_->CreatePathGeometry(&tri))) {
                ComPtr<ID2D1GeometrySink> sink;
                if (SUCCEEDED(tri->Open(&sink))) {
                    sink->BeginFigure(D2D1::Point2F(c.x - h * 0.24f, c.y - h * 0.36f), D2D1_FIGURE_BEGIN_FILLED);
                    sink->AddLine(D2D1::Point2F(c.x + h * 0.38f, c.y));
                    sink->AddLine(D2D1::Point2F(c.x - h * 0.24f, c.y + h * 0.36f));
                    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                    sink->Close();
                    d2dCtx_->FillGeometry(tri.Get(), b.Get());
                }
            }
            break;
        }
        case IconKind::Play: {
            ComPtr<ID2D1PathGeometry> tri;
            if (SUCCEEDED(d2dFactory_->CreatePathGeometry(&tri))) {
                ComPtr<ID2D1GeometrySink> sink;
                if (SUCCEEDED(tri->Open(&sink))) {
                    sink->BeginFigure(D2D1::Point2F(c.x - h * 0.45f, c.y - h * 0.55f), D2D1_FIGURE_BEGIN_FILLED);
                    sink->AddLine(D2D1::Point2F(c.x + h * 0.62f, c.y));
                    sink->AddLine(D2D1::Point2F(c.x - h * 0.45f, c.y + h * 0.55f));
                    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                    sink->Close();
                    d2dCtx_->FillGeometry(tri.Get(), b.Get());
                }
            }
            break;
        }
        case IconKind::Pause: {
            const float bw = size * 0.16f;
            const float bh = size * 0.56f;
            d2dCtx_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(c.x - bw * 1.6f, c.y - bh * 0.5f, c.x - bw * 0.6f, c.y + bh * 0.5f), 1.5f, 1.5f), b.Get());
            d2dCtx_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(c.x + bw * 0.6f, c.y - bh * 0.5f, c.x + bw * 1.6f, c.y + bh * 0.5f), 1.5f, 1.5f), b.Get());
            break;
        }
        case IconKind::Stop: {
            const float s = size * 0.26f;
            d2dCtx_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(c.x - s, c.y - s, c.x + s, c.y + s), 2.0f, 2.0f), b.Get());
            break;
        }
        case IconKind::FolderFilm: {
            D2D1_ROUNDED_RECT frame = D2D1::RoundedRect(
                D2D1::RectF(c.x - h * 0.9f, c.y - h * 0.68f, c.x + h * 0.9f, c.y + h * 0.68f), 3.0f, 3.0f);
            d2dCtx_->DrawRoundedRectangle(frame, b.Get(), strokeWidth);
            ComPtr<ID2D1PathGeometry> tri;
            if (SUCCEEDED(d2dFactory_->CreatePathGeometry(&tri))) {
                ComPtr<ID2D1GeometrySink> sink;
                if (SUCCEEDED(tri->Open(&sink))) {
                    sink->BeginFigure(D2D1::Point2F(c.x - h * 0.16f, c.y - h * 0.26f), D2D1_FIGURE_BEGIN_FILLED);
                    sink->AddLine(D2D1::Point2F(c.x + h * 0.28f, c.y));
                    sink->AddLine(D2D1::Point2F(c.x - h * 0.16f, c.y + h * 0.26f));
                    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                    sink->Close();
                    d2dCtx_->FillGeometry(tri.Get(), b.Get());
                }
            }
            break;
        }
        case IconKind::SettingsGear: {
            d2dCtx_->DrawEllipse(D2D1::Ellipse(c, h * 0.34f, h * 0.34f), b.Get(), strokeWidth);
            for (int i = 0; i < 8; ++i) {
                float ang = i * (3.14159265f / 4.0f);
                float r1 = h * 0.56f;
                float r2 = h * 0.80f;
                d2dCtx_->DrawLine(
                    D2D1::Point2F(c.x + std::cos(ang) * r1, c.y + std::sin(ang) * r1),
                    D2D1::Point2F(c.x + std::cos(ang) * r2, c.y + std::sin(ang) * r2),
                    b.Get(), strokeWidth, strokeStyle.Get());
            }
            break;
        }
        case IconKind::BackArrow: {
            d2dCtx_->DrawLine(D2D1::Point2F(c.x + h * 0.6f, c.y), D2D1::Point2F(c.x - h * 0.55f, c.y), b.Get(), strokeWidth, strokeStyle.Get());
            d2dCtx_->DrawLine(D2D1::Point2F(c.x - h * 0.1f, c.y - h * 0.45f), D2D1::Point2F(c.x - h * 0.55f, c.y), b.Get(), strokeWidth, strokeStyle.Get());
            d2dCtx_->DrawLine(D2D1::Point2F(c.x - h * 0.1f, c.y + h * 0.45f), D2D1::Point2F(c.x - h * 0.55f, c.y), b.Get(), strokeWidth, strokeStyle.Get());
            break;
        }
        case IconKind::Monitor: {
            d2dCtx_->DrawRoundedRectangle(
                D2D1::RoundedRect(D2D1::RectF(c.x - h * 0.85f, c.y - h * 0.62f, c.x + h * 0.85f, c.y + h * 0.42f), 2.5f, 2.5f),
                b.Get(), strokeWidth);
            d2dCtx_->DrawLine(D2D1::Point2F(c.x, c.y + h * 0.42f), D2D1::Point2F(c.x, c.y + h * 0.76f), b.Get(), strokeWidth, strokeStyle.Get());
            d2dCtx_->DrawLine(D2D1::Point2F(c.x - h * 0.42f, c.y + h * 0.76f), D2D1::Point2F(c.x + h * 0.42f, c.y + h * 0.76f), b.Get(), strokeWidth, strokeStyle.Get());
            break;
        }
        case IconKind::Minimize: {
            d2dCtx_->DrawLine(D2D1::Point2F(c.x - h * 0.55f, c.y), D2D1::Point2F(c.x + h * 0.55f, c.y), b.Get(), strokeWidth, strokeStyle.Get());
            break;
        }
        case IconKind::Close: {
            float d = h * 0.48f;
            d2dCtx_->DrawLine(D2D1::Point2F(c.x - d, c.y - d), D2D1::Point2F(c.x + d, c.y + d), b.Get(), strokeWidth, strokeStyle.Get());
            d2dCtx_->DrawLine(D2D1::Point2F(c.x + d, c.y - d), D2D1::Point2F(c.x - d, c.y + d), b.Get(), strokeWidth, strokeStyle.Get());
            break;
        }
        case IconKind::Check: {
            d2dCtx_->DrawLine(D2D1::Point2F(c.x - h * 0.48f, c.y + h * 0.05f), D2D1::Point2F(c.x - h * 0.12f, c.y + h * 0.42f), b.Get(), strokeWidth, strokeStyle.Get());
            d2dCtx_->DrawLine(D2D1::Point2F(c.x - h * 0.12f, c.y + h * 0.42f), D2D1::Point2F(c.x + h * 0.52f, c.y - h * 0.36f), b.Get(), strokeWidth, strokeStyle.Get());
            break;
        }
        case IconKind::VolumeOn:
        case IconKind::VolumeOff: {
            d2dCtx_->DrawLine(D2D1::Point2F(c.x - h * 0.6f, c.y - h * 0.25f), D2D1::Point2F(c.x - h * 0.2f, c.y - h * 0.25f), b.Get(), strokeWidth, strokeStyle.Get());
            d2dCtx_->DrawLine(D2D1::Point2F(c.x - h * 0.2f, c.y - h * 0.25f), D2D1::Point2F(c.x + h * 0.2f, c.y - h * 0.55f), b.Get(), strokeWidth, strokeStyle.Get());
            d2dCtx_->DrawLine(D2D1::Point2F(c.x + h * 0.2f, c.y - h * 0.55f), D2D1::Point2F(c.x + h * 0.2f, c.y + h * 0.55f), b.Get(), strokeWidth, strokeStyle.Get());
            d2dCtx_->DrawLine(D2D1::Point2F(c.x + h * 0.2f, c.y + h * 0.55f), D2D1::Point2F(c.x - h * 0.2f, c.y + h * 0.25f), b.Get(), strokeWidth, strokeStyle.Get());
            d2dCtx_->DrawLine(D2D1::Point2F(c.x - h * 0.2f, c.y + h * 0.25f), D2D1::Point2F(c.x - h * 0.6f, c.y + h * 0.25f), b.Get(), strokeWidth, strokeStyle.Get());
            d2dCtx_->DrawLine(D2D1::Point2F(c.x - h * 0.6f, c.y + h * 0.25f), D2D1::Point2F(c.x - h * 0.6f, c.y - h * 0.25f), b.Get(), strokeWidth, strokeStyle.Get());
            if (kind == IconKind::VolumeOff) {
                d2dCtx_->DrawLine(D2D1::Point2F(c.x + h * 0.42f, c.y - h * 0.24f), D2D1::Point2F(c.x + h * 0.80f, c.y + h * 0.24f), b.Get(), strokeWidth, strokeStyle.Get());
                d2dCtx_->DrawLine(D2D1::Point2F(c.x + h * 0.80f, c.y - h * 0.24f), D2D1::Point2F(c.x + h * 0.42f, c.y + h * 0.24f), b.Get(), strokeWidth, strokeStyle.Get());
            } else {
                d2dCtx_->DrawLine(D2D1::Point2F(c.x + h * 0.52f, c.y - h * 0.25f), D2D1::Point2F(c.x + h * 0.52f, c.y + h * 0.25f), b.Get(), strokeWidth, strokeStyle.Get());
                d2dCtx_->DrawLine(D2D1::Point2F(c.x + h * 0.78f, c.y - h * 0.42f), D2D1::Point2F(c.x + h * 0.78f, c.y + h * 0.42f), b.Get(), strokeWidth, strokeStyle.Get());
            }
            break;
        }
    }
}

} // namespace videsk::ui
