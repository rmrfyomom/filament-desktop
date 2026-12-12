#pragma once

#include "scene/Gfx.h"
#include "scene/Label.h"
#include "scene/Screen.h"
#include "scene/Theme.h"

#include <map>
#include <string>
#include <vector>

namespace fd {

struct MenuItem {
    enum Kind { Action, Toggle, Stepper, Separator, Info } kind = Action;
    std::string label;
    std::string detail;     // Action / Info: the shortcut; Stepper: the value
    bool on = false;        // Toggle
    bool enabled = true;
    int id = 0;             // what the item does (the owner's choice)
};

// A drop-down menu under the menu bar: one picture, composed on the CPU from rasterized text
// and drawn shapes, shown by a crisp label (one texel per device pixel, drawn by the overlay
// view without tone mapping), so text stays as sharp as the system draws it.
class MenuPanel {
public:
    struct Hit {
        bool inside = false;   // over the panel at all
        int item = -1;         // index into the items, -1 between them
        int part = 0;          // Stepper: -1 the minus button, +1 the plus button
    };

    void create(Gfx& gfx);
    void destroy(Gfx& gfx);
    // shows `items` with the panel's top-left corner at (x, y) points (its top-right corner if
    // alignRight); `owner` tells menus apart
    void open(int owner, std::vector<MenuItem> items, float x, float y, bool alignRight = false);
    void setItems(std::vector<MenuItem> items);   // new state while open (a toggle flipped)
    void close() { mOwner = -1; }
    void setAnchor(float x, float y) { mAnchorX = x; mY = y; mX = mAlignRight ? x - mW : x; }
    bool isOpen() const { return mOwner >= 0; }
    int owner() const { return mOwner; }
    std::vector<MenuItem> const& items() const { return mItems; }

    void setPointer(float x, float y) { mPointerX = x; mPointerY = y; }
    Hit hitTest(float x, float y) const;
    void update(Gfx& gfx, float dt, Screen const& screen, Theme const& theme);

private:
    struct Row { float y = 0, h = 0; };
    Bitmap const& text(Gfx& gfx, std::string const& s, float size, int weight, float4 color, float dpr);
    void compose(Gfx& gfx, Theme const& theme, float dpr);

    Label mLabel;
    int mOwner = -1;
    std::vector<MenuItem> mItems;
    std::vector<Row> mRows;     // points, from the panel's top
    float mX = 0, mY = 0, mW = 0, mH = 0;
    float mAnchorX = 0;
    bool mAlignRight = false;
    float mPointerX = -1, mPointerY = -1;
    float mOpacity = 0.0f;
    bool mDirty = true;
    int mHover = -1, mHoverPart = 0;
    float mDpr = 0;
    Theme::Kind mThemeKind = Theme::Kind::Light;
    std::map<std::string, Bitmap> mTextCache;
};

} // namespace fd
