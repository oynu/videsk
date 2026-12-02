#include "ui/controls.hpp"
#include "ui/theme.hpp"

namespace videsk::ui {

void DrawPrimaryButton(
    GlassRenderer& r,
    const D2D1_RECT_F& rect,
    const std::wstring& label,
    bool hovered,
    bool pressed,
    bool enabled)
{
    D2D1_COLOR_F fill = theme::kBtnPrimaryFill;
    D2D1_COLOR_F textColor = theme::kBtnPrimaryText;
    if (!enabled) {
        fill = theme::kBtnPrimaryDisabled;
        textColor = theme::kTextDisabled;
    } else if (pressed) {
        fill = theme::kBtnPrimaryPress;
    } else if (hovered) {
        fill = theme::kBtnPrimaryHover;
    }

    r.DrawRoundedFill(rect, theme::kCornerButton, fill);
    r.DrawText(label, rect, 13.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, textColor,
               DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
}

void DrawSecondaryButton(
    GlassRenderer& r,
    const D2D1_RECT_F& rect,
    const std::wstring& label,
    bool hovered,
    bool pressed,
    bool enabled,
    bool activeStyle)
{
    D2D1_COLOR_F fill = activeStyle ? theme::Rgba(1, 1, 1, 0.14f) : theme::kBtnSecondaryFill;
    D2D1_COLOR_F border = activeStyle ? theme::kGlassBorderStrong : theme::kGlassBorder;
    D2D1_COLOR_F textColor = enabled ? theme::kTextPrimary : theme::kTextDisabled;

    if (enabled) {
        if (pressed) fill = theme::kBtnSecondaryPress;
        else if (hovered) fill = theme::kBtnSecondaryHover;
    }

    r.DrawGlassPanel(rect, theme::kCornerButton, fill, border, false);
    r.DrawText(label, rect, 13.0f, DWRITE_FONT_WEIGHT_MEDIUM, textColor,
               DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
}

void DrawIconButton(
    GlassRenderer& r,
    const D2D1_RECT_F& rect,
    IconKind icon,
    bool hovered,
    bool pressed,
    bool enabled,
    bool bordered)
{
    D2D1_COLOR_F fill = bordered ? theme::kBtnSecondaryFill : theme::Rgba(1, 1, 1, 0.0f);
    if (enabled) {
        if (pressed) fill = theme::kBtnSecondaryPress;
        else if (hovered) fill = theme::kBtnSecondaryHover;
    }
    if (bordered) {
        r.DrawGlassPanel(rect, theme::kCornerButton, fill, theme::kGlassBorder, false);
    } else if (hovered || pressed) {
        r.DrawRoundedFill(rect, 7.0f, fill);
    }

    D2D1_POINT_2F center = D2D1::Point2F((rect.left + rect.right) * 0.5f, (rect.top + rect.bottom) * 0.5f);
    D2D1_COLOR_F ic = enabled ? (hovered ? theme::kTextPrimary : theme::kTextSecondary) : theme::kTextDisabled;
    r.DrawIcon(icon, center, 14.0f, ic, 1.55f);
}

void DrawToggleSwitch(
    GlassRenderer& r,
    D2D1_POINT_2F topLeft,
    bool on,
    bool hovered)
{
    const float w = 38.0f;
    const float h = 22.0f;
    const D2D1_RECT_F track = D2D1::RectF(topLeft.x, topLeft.y, topLeft.x + w, topLeft.y + h);
    D2D1_COLOR_F trackCol = on ? theme::kToggleTrackOn : theme::kToggleTrackOff;
    if (hovered && !on) trackCol = theme::Rgba(1, 1, 1, 0.22f);
    r.DrawRoundedFill(track, h * 0.5f, trackCol);
    if (!on) {
        r.DrawRoundedStroke(track, h * 0.5f, theme::kGlassBorder, 1.0f);
    }

    const float knobR = 7.5f;
    const float cx = on ? (topLeft.x + w - 11.0f) : (topLeft.x + 11.0f);
    const float cy = topLeft.y + h * 0.5f;
    r.DrawCircleFill(D2D1::Point2F(cx, cy), knobR, on ? theme::kToggleKnobOn : theme::kToggleKnobOff);
}

void DrawSegmentedControl(
    GlassRenderer& r,
    ControlRegistry& reg,
    int baseId,
    const D2D1_RECT_F& rect,
    const std::vector<std::wstring>& labels,
    int selectedIndex,
    int hoveredId,
    const std::function<void(int)>& onSelect)
{
    if (labels.empty()) return;
    r.DrawGlassPanel(rect, theme::kCornerButton, theme::kGlassFill, theme::kGlassBorder, false);

    const float pad = 3.0f;
    const float innerW = (rect.right - rect.left) - pad * 2.0f;
    const float segW = innerW / static_cast<float>(labels.size());

    for (size_t i = 0; i < labels.size(); ++i) {
        const int id = baseId + static_cast<int>(i);
        D2D1_RECT_F seg = D2D1::RectF(
            rect.left + pad + segW * static_cast<float>(i),
            rect.top + pad,
            rect.left + pad + segW * static_cast<float>(i + 1),
            rect.bottom - pad);
        const bool sel = (static_cast<int>(i) == selectedIndex);
        const bool hov = (hoveredId == id);
        if (sel) {
            r.DrawRoundedFill(seg, 6.5f, theme::kBtnPrimaryFill);
        } else if (hov) {
            r.DrawRoundedFill(seg, 6.5f, theme::Rgba(1, 1, 1, 0.08f));
        }
        r.DrawText(labels[i], seg, 12.0f,
                   sel ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_MEDIUM,
                   sel ? theme::kBtnPrimaryText : theme::kTextSecondary,
                   DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        reg.Add(id, seg, true, [onSelect, i]() {
            if (onSelect) onSelect(static_cast<int>(i));
        });
    }
}

} // namespace videsk::ui
