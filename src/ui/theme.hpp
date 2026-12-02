#pragma once
#include "common/win_headers.hpp"

namespace videsk::ui::theme {

inline D2D1_COLOR_F Rgba(float r, float g, float b, float a = 1.0f) {
    return D2D1::ColorF(r, g, b, a);
}

inline D2D1_COLOR_F Grey(float v, float a = 1.0f) {
    return D2D1::ColorF(v, v, v, a);
}

// Strict monochrome black / white / neutral grey Liquid Glass palette
inline const D2D1_COLOR_F kWindowTint          = Rgba(0.043f, 0.043f, 0.050f, 0.56f);
inline const D2D1_COLOR_F kWindowInnerBorder   = Rgba(1.0f, 1.0f, 1.0f, 0.14f);

inline const D2D1_COLOR_F kGlassFill           = Rgba(1.0f, 1.0f, 1.0f, 0.048f);
inline const D2D1_COLOR_F kGlassFillHover      = Rgba(1.0f, 1.0f, 1.0f, 0.082f);
inline const D2D1_COLOR_F kGlassFillElevated   = Rgba(1.0f, 1.0f, 1.0f, 0.072f);
inline const D2D1_COLOR_F kGlassHeaderPill     = Rgba(1.0f, 1.0f, 1.0f, 0.062f);
inline const D2D1_COLOR_F kGlassOverlayDark    = Rgba(0.03f, 0.03f, 0.04f, 0.72f);

inline const D2D1_COLOR_F kGlassBorder         = Rgba(1.0f, 1.0f, 1.0f, 0.105f);
inline const D2D1_COLOR_F kGlassBorderStrong   = Rgba(1.0f, 1.0f, 1.0f, 0.18f);
inline const D2D1_COLOR_F kSpecularTop         = Rgba(1.0f, 1.0f, 1.0f, 0.22f);
inline const D2D1_COLOR_F kSpecularBottom      = Rgba(1.0f, 1.0f, 1.0f, 0.02f);

inline const D2D1_COLOR_F kBtnPrimaryFill      = Rgba(0.961f, 0.961f, 0.969f, 1.0f);
inline const D2D1_COLOR_F kBtnPrimaryHover     = Rgba(1.0f, 1.0f, 1.0f, 1.0f);
inline const D2D1_COLOR_F kBtnPrimaryPress     = Rgba(0.84f, 0.84f, 0.86f, 1.0f);
inline const D2D1_COLOR_F kBtnPrimaryText      = Rgba(0.04f, 0.04f, 0.05f, 1.0f);
inline const D2D1_COLOR_F kBtnPrimaryDisabled  = Rgba(1.0f, 1.0f, 1.0f, 0.14f);

inline const D2D1_COLOR_F kBtnSecondaryFill    = Rgba(1.0f, 1.0f, 1.0f, 0.075f);
inline const D2D1_COLOR_F kBtnSecondaryHover   = Rgba(1.0f, 1.0f, 1.0f, 0.135f);
inline const D2D1_COLOR_F kBtnSecondaryPress   = Rgba(1.0f, 1.0f, 1.0f, 0.05f);

inline const D2D1_COLOR_F kTextPrimary         = Rgba(0.961f, 0.961f, 0.969f, 1.0f);
inline const D2D1_COLOR_F kTextSecondary       = Rgba(0.631f, 0.631f, 0.651f, 1.0f);
inline const D2D1_COLOR_F kTextMuted           = Rgba(0.431f, 0.431f, 0.451f, 1.0f);
inline const D2D1_COLOR_F kTextDisabled        = Rgba(1.0f, 1.0f, 1.0f, 0.32f);

inline const D2D1_COLOR_F kStatusActiveDot     = Rgba(0.98f, 0.98f, 0.99f, 1.0f);
inline const D2D1_COLOR_F kStatusActiveHalo    = Rgba(1.0f, 1.0f, 1.0f, 0.22f);
inline const D2D1_COLOR_F kStatusPausedDot     = Rgba(0.50f, 0.50f, 0.54f, 1.0f);

inline const D2D1_COLOR_F kToggleTrackOn       = Rgba(0.961f, 0.961f, 0.969f, 1.0f);
inline const D2D1_COLOR_F kToggleKnobOn        = Rgba(0.05f, 0.05f, 0.06f, 1.0f);
inline const D2D1_COLOR_F kToggleTrackOff      = Rgba(1.0f, 1.0f, 1.0f, 0.14f);
inline const D2D1_COLOR_F kToggleKnobOff       = Rgba(0.84f, 0.84f, 0.86f, 1.0f);

inline constexpr float kCornerWindow = 12.0f;
inline constexpr float kCornerCard   = 14.0f;
inline constexpr float kCornerPill   = 10.0f;
inline constexpr float kCornerButton = 9.0f;

} // namespace videsk::ui::theme
