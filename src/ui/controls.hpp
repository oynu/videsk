#pragma once
#include "ui/glass_renderer.hpp"
#include <functional>
#include <string>
#include <vector>

namespace videsk::ui {

struct HitTarget {
    int id = 0;
    D2D1_RECT_F rect{};
    bool enabled = true;
    std::function<void()> onClick;
};

class ControlRegistry {
public:
    void Clear() { targets_.clear(); }

    void Add(int id, const D2D1_RECT_F& rect, bool enabled, std::function<void()> onClick) {
        targets_.push_back({id, rect, enabled, std::move(onClick)});
    }

    int HitTest(float x, float y) const {
        for (auto it = targets_.rbegin(); it != targets_.rend(); ++it) {
            if (x >= it->rect.left && x <= it->rect.right && y >= it->rect.top && y <= it->rect.bottom) {
                return it->enabled ? it->id : -1;
            }
        }
        return -1;
    }

    bool Invoke(int id) const {
        for (const auto& t : targets_) {
            if (t.id == id && t.enabled && t.onClick) {
                t.onClick();
                return true;
            }
        }
        return false;
    }

private:
    std::vector<HitTarget> targets_;
};

void DrawPrimaryButton(
    GlassRenderer& r,
    const D2D1_RECT_F& rect,
    const std::wstring& label,
    bool hovered,
    bool pressed,
    bool enabled);

void DrawSecondaryButton(
    GlassRenderer& r,
    const D2D1_RECT_F& rect,
    const std::wstring& label,
    bool hovered,
    bool pressed,
    bool enabled,
    bool activeStyle = false);

void DrawIconButton(
    GlassRenderer& r,
    const D2D1_RECT_F& rect,
    IconKind icon,
    bool hovered,
    bool pressed,
    bool enabled = true,
    bool bordered = true);

void DrawToggleSwitch(
    GlassRenderer& r,
    D2D1_POINT_2F topLeft,
    bool on,
    bool hovered);

void DrawSegmentedControl(
    GlassRenderer& r,
    ControlRegistry& reg,
    int baseId,
    const D2D1_RECT_F& rect,
    const std::vector<std::wstring>& labels,
    int selectedIndex,
    int hoveredId,
    const std::function<void(int)>& onSelect);

} // namespace videsk::ui
