#pragma once
#include "common/win_headers.hpp"
#include "engine/d3d_device.hpp"

#include <string>

namespace videsk::ui {

enum class IconKind {
    VideskMark,
    Play,
    Pause,
    Stop,
    FolderFilm,
    SettingsGear,
    BackArrow,
    Monitor,
    Minimize,
    Close,
    Check,
    VolumeOn,
    VolumeOff
};

class GlassRenderer {
public:
    GlassRenderer() = default;
    ~GlassRenderer();

    GlassRenderer(const GlassRenderer&) = delete;
    GlassRenderer& operator=(const GlassRenderer&) = delete;

    bool Initialize(HWND hwnd, D3DVideoDevice& d3d, uint32_t physW, uint32_t physH, float dpiScale);
    void Shutdown();
    bool Resize(uint32_t physW, uint32_t physH, float dpiScale);

    bool BeginDraw();
    bool EndDraw();

    void SetPreviewRect(const D2D1_RECT_F& dipRect, float radiusDip, bool visible);
    IDCompositionVisual* PreviewVisual() const { return previewVisual_.Get(); }
    IDCompositionDevice* DCompDevice() const { return dcompDevice_.Get(); }

    float LogicalWidth() const { return logicalW_; }
    float LogicalHeight() const { return logicalH_; }
    float DpiScale() const { return dpiScale_; }

    void DrawGlassPanel(
        const D2D1_RECT_F& rect,
        float radius,
        const D2D1_COLOR_F& fill,
        const D2D1_COLOR_F& border,
        bool specularTop = true);

    void DrawRoundedFill(const D2D1_RECT_F& rect, float radius, const D2D1_COLOR_F& fill);
    void PunchTransparentHole(const D2D1_RECT_F& rect, float radius);
    void DrawRoundedStroke(const D2D1_RECT_F& rect, float radius, const D2D1_COLOR_F& stroke, float width = 1.0f);
    void DrawCircleFill(D2D1_POINT_2F center, float radius, const D2D1_COLOR_F& fill);

    void DrawText(
        const std::wstring& text,
        const D2D1_RECT_F& rect,
        float fontSize,
        DWRITE_FONT_WEIGHT weight,
        const D2D1_COLOR_F& color,
        DWRITE_TEXT_ALIGNMENT hAlign = DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT vAlign = DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
        bool trimEllipsis = true);

    float MeasureTextWidth(const std::wstring& text, float fontSize, DWRITE_FONT_WEIGHT weight);

    void DrawIcon(IconKind kind, D2D1_POINT_2F center, float size, const D2D1_COLOR_F& color, float strokeWidth = 1.6f);

    void PushClip(const D2D1_RECT_F& rect);
    void PopClip();

private:
    bool CreateSwapChainResources(uint32_t physW, uint32_t physH);
    void ReleaseSwapChainResources();
    ComPtr<ID2D1SolidColorBrush> Brush(const D2D1_COLOR_F& c);

    HWND hwnd_ = nullptr;
    D3DVideoDevice* d3d_ = nullptr;
    float dpiScale_ = 1.0f;
    uint32_t physW_ = 1;
    uint32_t physH_ = 1;
    float logicalW_ = 920.0f;
    float logicalH_ = 640.0f;

    ComPtr<ID2D1Factory3> d2dFactory_;
    ComPtr<ID2D1Device2> d2dDevice_;
    ComPtr<ID2D1DeviceContext2> d2dCtx_;
    ComPtr<IDWriteFactory> dwriteFactory_;
    ComPtr<ID2D1SolidColorBrush> scratchBrush_;

    ComPtr<IDXGISwapChain1> swapChain_;
    ComPtr<ID2D1Bitmap1> targetBitmap_;

    ComPtr<IDCompositionDevice> dcompDevice_;
    ComPtr<IDCompositionTarget> dcompTarget_;
    ComPtr<IDCompositionVisual> rootVisual_;
    ComPtr<IDCompositionVisual> uiVisual_;
    ComPtr<IDCompositionVisual> previewVisual_;
    ComPtr<IDCompositionRectangleClip> previewClip_;
    bool previewAttached_ = false;
};

} // namespace videsk::ui
