// SPDX-License-Identifier: MIT
#pragma once

#include <cairo/cairo.h>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace openfalcon {

enum class UnitType : uint8_t {
    Auto = 0,
    Px,
    Percent,
    Vw,
    Vh
};

struct CssLength {
    UnitType unit = UnitType::Auto;
    float value = 0.0f;

    bool isAuto() const { return unit == UnitType::Auto; }
    float resolve(float parent_px, float vw_px = 800.0f, float vh_px = 254.0f) const {
        switch (unit) {
            case UnitType::Px: return value;
            case UnitType::Percent: return parent_px * (value * 0.01f);
            case UnitType::Vw: return vw_px * (value * 0.01f);
            case UnitType::Vh: return vh_px * (value * 0.01f);
            case UnitType::Auto:
            default: return NAN;
        }
    }
};

enum class FlexDir : uint8_t { Column = 0, Row = 1 };
enum class Justify : uint8_t { FlexStart = 0, Center, FlexEnd, SpaceBetween, SpaceAround, SpaceEvenly };
enum class Align : uint8_t { Auto = 0, Stretch, FlexStart, Center, FlexEnd };
enum class PositionType : uint8_t { Relative = 0, Absolute = 1, Fixed = 2 };
enum class TextAlign : uint8_t { Left = 0, Center = 1, Right = 2 };

struct ColorRGBA {
    float r = 0.0f, g = 0.0f, b = 0.0f, a = 0.0f;
    bool isVisible() const { return a > 0.002f; }
};

struct ComputedStyle {
    bool displayNone = false;
    PositionType position = PositionType::Relative;
    FlexDir flexDirection = FlexDir::Column; // nvue default is column!
    bool flexWrap = false;
    float flexGrow = 0.0f;
    float flexShrink = 1.0f;
    bool flexShrinkExplicit = false;
    CssLength flexBasis;

    Justify justifyContent = Justify::FlexStart;
    Align alignItems = Align::Stretch;
    Align alignSelf = Align::Auto;

    CssLength width, height;
    CssLength minWidth, minHeight;
    CssLength maxWidth, maxHeight;

    CssLength left, top, right, bottom;

    CssLength paddingTop{UnitType::Px, 0}, paddingRight{UnitType::Px, 0},
              paddingBottom{UnitType::Px, 0}, paddingLeft{UnitType::Px, 0};
    CssLength marginTop{UnitType::Px, 0}, marginRight{UnitType::Px, 0},
              marginBottom{UnitType::Px, 0}, marginLeft{UnitType::Px, 0};

    float borderTopWidth = 0, borderRightWidth = 0, borderBottomWidth = 0, borderLeftWidth = 0;
    ColorRGBA borderColor{0, 0, 0, 0};
    float borderRadius = 0.0f;

    ColorRGBA backgroundColor{0, 0, 0, 0};
    ColorRGBA color{0.96f, 0.96f, 0.97f, 1.0f}; // high-contrast light text default on pure-black UI
    float opacity = 1.0f;
    bool overflowHidden = false;

    float fontSize = 24.0f;
    int fontWeight = 400;
    TextAlign textAlign = TextAlign::Left;
    int maxLines = 0; // 0 = unlimited
    float lineHeight = 0.0f;
    float letterSpacing = 0.0f;

    float translateX = 0.0f;
    float translateY = 0.0f;
};

struct LayoutBox {
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;
    float contentW = 0.0f;
    float contentH = 0.0f;
};

struct DomNode {
    int id = 0;
    std::string tag;
    std::string text; // for #text or <text>
    std::unordered_map<std::string, std::string> attrs;
    std::unordered_map<std::string, std::string> rawStyle;
    ComputedStyle style;
    LayoutBox layout;

    DomNode *parent = nullptr;
    std::vector<DomNode *> children;

    // Scroll state for <scroller> / <list>
    float scrollX = 0.0f;
    float scrollY = 0.0f;
    bool hasEventClick = false;
    bool hasEventScroll = false;
    bool hasEventTouch = false;
    bool hasEventInput = false;
    bool hasEventAppear = false;
    bool hasEventDisappear = false;
    bool hasEventLoad = false;
    bool hasEventError = false;
    bool hasEventLoadmore = false;
    bool isAppeared = false;
    float lastLoadmoreContentH = -1.0f;

    std::string notifiedImgSrc;
    int8_t notifiedImgState = 0; // 0 = none, 1 = load, -1 = error

    // Optional canvas surface for <canvas>
    cairo_surface_t *canvasSurface = nullptr;
    uint32_t canvasGen = 0;

    ~DomNode() {
        if (canvasSurface) {
            cairo_surface_destroy(canvasSurface);
            canvasSurface = nullptr;
        }
    }

    std::string collectText() const {
        if (!text.empty()) return text;
        auto it = attrs.find("value");
        if (it != attrs.end() && tag == "text") return it->second;
        std::string res;
        for (const auto *ch : children) {
            if (ch->tag == "#text") res += ch->text;
        }
        return res;
    }

    bool isScrollable() const {
        return tag == "scroller" || tag == "list";
    }

    bool isHorizontalScroller() const {
        if (!isScrollable()) return false;
        auto it = attrs.find("scrollDirection");
        if (it != attrs.end() && it->second == "horizontal") return true;
        auto it2 = attrs.find("scroll-direction");
        if (it2 != attrs.end() && it2->second == "horizontal") return true;
        return style.flexDirection == FlexDir::Row;
    }
};

CssLength parseCssLength(const std::string &str);
ColorRGBA parseCssColor(const std::string &str);
void applyStyleProp(ComputedStyle &st, const std::string &key, const std::string &val,
                    float vw = 800.0f, float vh = 254.0f);

void computeFlexLayout(DomNode *root, float viewportW, float viewportH, cairo_t *measureCr);

} // namespace openfalcon
