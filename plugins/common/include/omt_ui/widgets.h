// SPDX-License-Identifier: MIT
// OMT Audio Bridge - custom VSTGUI views shared by the three plugins. They
// read the active theme through a pointer owned by the editor, so a theme
// change is just a redraw.
#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include "omt_ui/strings.h"
#include "omt_ui/theme.h"
#include "vstgui/lib/cbitmap.h"
#include "vstgui/lib/cdrawcontext.h"
#include "vstgui/lib/cdrawmethods.h"
#include "vstgui/lib/cgradient.h"
#include "vstgui/lib/cgraphicspath.h"
#include "vstgui/lib/controls/ccontrol.h"
#include "vstgui/lib/controls/coptionmenu.h"
#include "vstgui/lib/controls/cslider.h"
#include "vstgui/lib/controls/ctextedit.h"
#include "vstgui/lib/events.h"

namespace omtui {

using namespace VSTGUI;

constexpr int kMaxCh = 32;  // channels of an OMT source

/// Who fills a channel of the source, for ChannelMapView.
enum ChannelUse : unsigned char { kChFree = 0, kChMine = 1, kChOther = 2, kChOverlap = 3 };

inline SharedPointer<CFontDesc> font(double size, int32_t style = 0) {
    return makeOwned<CFontDesc>(kSystemFont->getName(), size, style);
}
inline const SharedPointer<CFontDesc>& fontTitle() { static auto f = font(21, kBoldFace); return f; }
inline const SharedPointer<CFontDesc>& fontLabel() { static auto f = font(14); return f; }
inline const SharedPointer<CFontDesc>& fontField() { static auto f = font(13); return f; }
inline const SharedPointer<CFontDesc>& fontSmall() { static auto f = font(12); return f; }
inline const SharedPointer<CFontDesc>& fontTiny() { static auto f = font(10); return f; }

inline std::string fmt(const char* f, double v) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), f, v);
    return buf;
}

inline void fillRound(CDrawContext* ctx, const CRect& r, double radius, const CColor& fill, const CColor& border,
               double borderWidth = 1.0) {
    SharedPointer<CGraphicsPath> path = owned(ctx->createRoundRectGraphicsPath(r, radius));
    if (!path) return;
    if (fill.alpha > 0) {
        ctx->setFillColor(fill);
        ctx->drawGraphicsPath(path, CDrawContext::kPathFilled);
    }
    if (border.alpha > 0 && borderWidth > 0) {
        ctx->setFrameColor(border);
        ctx->setLineWidth(borderWidth);
        ctx->drawGraphicsPath(path, CDrawContext::kPathStroked);
    }
}

inline void fillGradient(CDrawContext* ctx, const CRect& r, double radius, const CColor& a, const CColor& b,
                  const CPoint& from, const CPoint& to) {
    SharedPointer<CGraphicsPath> path = owned(ctx->createRoundRectGraphicsPath(r, radius));
    SharedPointer<CGradient> g = owned(CGradient::create(0.0, 1.0, a, b));
    if (path && g) ctx->fillLinearGradient(path, *g, from, to, false);
}

inline void chevron(CDrawContext* ctx, const CRect& field, const CColor& c) {
    const double cx = field.right - 16, cy = field.getCenter().y;
    SharedPointer<CGraphicsPath> p = owned(ctx->createGraphicsPath());
    if (!p) return;
    p->beginSubpath(CPoint(cx - 4.5, cy - 2));
    p->addLine(CPoint(cx, cy + 2.5));
    p->addLine(CPoint(cx + 4.5, cy - 2));
    ctx->setFrameColor(c);
    ctx->setLineWidth(1.5);
    ctx->setLineStyle(CLineStyle(CLineStyle::kLineCapRound, CLineStyle::kLineJoinRound));
    ctx->drawGraphicsPath(p, CDrawContext::kPathStroked);
}

/// OMT logo ring, traced from "INTERFAZ VISUAL/OMTLogo.png" (226 x 282 px):
/// rounded-rectangle-like ring in four colours whose joints are arrow tips.
/// Always drawn with its original proportions and colours, in both themes.
class LogoView : public CView {
public:
    explicit LogoView(const CRect& r) : CView(r) { setMouseEnabled(false); }

    void draw(CDrawContext* ctx) override {
        ctx->setDrawMode(kAntiAliasing | kNonIntegralMode);
        const CRect v = getViewSize();
        const double k = std::min(v.getWidth() / 226.0, v.getHeight() / 282.0);
        const CPoint c = v.getCenter();
        auto at = [&](double x, double y) { return CPoint(c.x + x * k, c.y + y * k); };  // logo px from its centre
        // Superellipse point; angle in degrees, 0 = right, 90 = down.
        auto ring = [&](double deg, double rx, double ry, double n) {
            const double a = deg * 3.14159265358979323846 / 180.0;
            const double cs = std::cos(a), sn = std::sin(a);
            const double x = std::copysign(std::pow(std::fabs(cs), 2 / n), cs);
            const double y = std::copysign(std::pow(std::fabs(sn), 2 / n), sn);
            return at(rx * x, ry * y);
        };
        // Quadrants clockwise. Each ends in an arrow tip that enters the next one.
        struct Part { double a0; CColor colour; CPoint tail, tip; };
        const CPoint left = at(-84, -27), top = at(21, -117), right = at(85, 24), bottom = at(-21, 116);
        const Part parts[] = {
            {180, CColor(8, 58, 88), left, top},         // navy, top left
            {270, CColor(106, 181, 229), top, right},    // sky, top right
            {0, CColor(46, 151, 213), right, bottom},    // blue, bottom right
            {90, CColor(0, 102, 163), bottom, left},     // deep blue, bottom left
        };
        for (const Part& p : parts) {
            SharedPointer<CGraphicsPath> path = owned(ctx->createGraphicsPath());
            if (!path) continue;
            constexpr int n = 24;
            path->beginSubpath(p.tail);
            for (int i = 0; i <= n; ++i) path->addLine(ring(p.a0 + 90.0 * i / n, 113, 141, 2.5));
            path->addLine(p.tip);
            for (int i = n; i >= 0; --i) path->addLine(ring(p.a0 + 90.0 * i / n, 56, 93.5, 2.65));
            path->closeSubpath();
            ctx->setFillColor(p.colour);
            ctx->drawGraphicsPath(path, CDrawContext::kPathFilled);
        }
        setDirty(false);
    }
};

class ThemeButton : public CControl {
public:
    ThemeButton(const CRect& r, IControlListener* l, int32_t tag, const Theme* const* theme) : CControl(r, l, tag), theme_(theme) {}

    void draw(CDrawContext* ctx) override {
        const Theme& t = **theme_;
        ctx->setDrawMode(kAntiAliasing | kNonIntegralMode);
        const CRect r = getViewSize();
        fillRound(ctx, r, 7, t.field, t.fieldBorder);
        const CPoint c = r.getCenter();
        ctx->setFillColor(t.label);
        ctx->setFrameColor(t.label);
        if (t.dark) {
            // sun: click for the light theme
            ctx->drawEllipse(CRect(c.x - 4.5, c.y - 4.5, c.x + 4.5, c.y + 4.5), kDrawFilled);
            ctx->setLineWidth(1.6);
            ctx->setLineStyle(CLineStyle(CLineStyle::kLineCapRound));
            for (int i = 0; i < 8; ++i) {
                const double a = i * 3.14159265358979 / 4;
                ctx->drawLine(CPoint(c.x + 7 * std::cos(a), c.y + 7 * std::sin(a)),
                              CPoint(c.x + 9.5 * std::cos(a), c.y + 9.5 * std::sin(a)));
            }
        } else {
            // moon: click for the dark theme
            ctx->drawEllipse(CRect(c.x - 7, c.y - 7, c.x + 7, c.y + 7), kDrawFilled);
            ctx->setFillColor(t.field);
            ctx->drawEllipse(CRect(c.x - 3, c.y - 10, c.x + 10, c.y + 3), kDrawFilled);
        }
        setDirty(false);
    }
    void onMouseDownEvent(MouseDownEvent& event) override {
        if (!event.buttonState.isLeft()) return;
        beginEdit();
        setValue(getValue() > 0.5f ? 0.f : 1.f);
        valueChanged();
        endEdit();
        event.consumed = true;
    }
    CLASS_METHODS(ThemeButton, CControl)

private:
    const Theme* const* theme_;
};

class ThemedSlider : public CSlider {
public:
    ThemedSlider(const CRect& r, IControlListener* l, int32_t tag, const Theme* const* theme)
        : CSlider(r, l, tag, 0, static_cast<int32_t>(r.getWidth()), nullptr, nullptr), theme_(theme) {}

    /// Double click or Alt+click: back to getDefaultValue().
    void onMouseDownEvent(MouseDownEvent& event) override {
        if (event.buttonState.isLeft() && (event.clickCount == 2 || event.modifiers.has(ModifierKey::Alt))) {
            beginEdit();
            setValue(getDefaultValue());
            valueChanged();
            endEdit();
            invalid();
            event.consumed = true;
            event.ignoreFollowUpMoveAndUpEvents(true);
            return;
        }
        CSlider::onMouseDownEvent(event);
    }

    void draw(CDrawContext* ctx) override {
        const Theme& t = **theme_;
        ctx->setDrawMode(kAntiAliasing | kNonIntegralMode);
        const CRect r = getViewSize();
        const double v = std::clamp<double>(getValueNormalized(), 0.0, 1.0);
        if (!t.sliderHandle) {
            fillRound(ctx, r, 4, t.track, t.fieldBorder);
            CRect f(r.left + 1, r.top + 1, r.left + 1 + (r.getWidth() - 2) * v, r.bottom - 1);
            if (f.getWidth() >= 2) fillGradient(ctx, f, 3, t.accentA, t.accentB, f.getTopLeft(), f.getTopRight());
        } else {
            const double cy = r.getCenter().y, hw = 7;
            CRect track(r.left + hw, cy - 4, r.right - hw, cy + 4);
            fillRound(ctx, track, 4, t.track, CColor(0, 0, 0, 0));
            const double x = track.left + track.getWidth() * v;
            CRect f(track.left, track.top, x, track.bottom);
            if (f.getWidth() >= 2) fillGradient(ctx, f, 4, t.accentA, t.accentB, f.getTopLeft(), f.getTopRight());
            CRect h(x - hw, r.top, x + hw, r.bottom);
            fillGradient(ctx, h, 4, t.handleA, t.handleB, h.getTopLeft(), h.getBottomLeft());
            fillRound(ctx, h, 4, CColor(0, 0, 0, 0), t.handleBorder);
        }
        setDirty(false);
    }

private:
    const Theme* const* theme_;
};

class MeterView : public CView {
public:
    MeterView(const CRect& r, const Theme* const* theme) : CView(r), theme_(theme) { setMouseEnabled(false); }

    void setStyle(bool withScale) { withScale_ = withScale; }

    void setData(const float* values, int count, std::vector<std::string> labels) {
        count = std::clamp(count, 0, kMaxCh);
        const auto now = std::chrono::steady_clock::now();
        for (int i = 0; i < count; ++i) {
            const auto k = static_cast<size_t>(i);
            values_[k] = values[i];
            if (values[i] >= peak_[k] || now - peakTime_[k] > std::chrono::milliseconds(1500)) {
                peak_[k] = values[i];
                peakTime_[k] = now;
            }
        }
        count_ = count;
        labels_ = std::move(labels);
        invalid();
    }

    void draw(CDrawContext* ctx) override {
        const Theme& t = **theme_;
        ctx->setDrawMode(kAntiAliasing | kNonIntegralMode);
        const CRect r = getViewSize();
        fillRound(ctx, r, 8, t.meterBack, t.meterBorder);
        const double scaleW = withScale_ ? 30 : 0;
        const double padX = 12 + scaleW, top = r.top + 12, labelH = 18;
        const double bottom = r.bottom - 8 - labelH, h = bottom - top;
        // Squared scale: 0/-6/-12/-18/-24 dB evenly spread, quieter levels compressed.
        auto frac = [](double db) { const double x = std::clamp((db + 60.0) / 60.0, 0.0, 1.0); return x * x; };
        auto yOf = [&](double db) { return bottom - h * frac(db); };

        // grid (+ dB scale on both sides for the insert view)
        ctx->setFont(fontTiny());
        ctx->setLineWidth(1);
        for (double db : {0.0, -6.0, -12.0, -18.0, -24.0, -36.0, -48.0}) {
            const double y = std::round(yOf(db)) + 0.5;
            ctx->setFrameColor(t.meterGrid);
            ctx->drawLine(CPoint(r.left + padX - 4, y), CPoint(r.right - padX + 4, y));
            if (withScale_) {
                const std::string s = db == 0 ? "0" : fmt("%.0f", db);
                ctx->setFontColor(t.meterLabel);
                ctx->drawString(s.c_str(), CRect(r.left + 6, y - 7, r.left + scaleW + 4, y + 7), kRightText);
                ctx->drawString(s.c_str(), CRect(r.right - scaleW - 4, y - 7, r.right - 6, y + 7), kLeftText);
            }
        }
        if (count_ <= 0) {
            ctx->setFontColor(t.meterLabel);
            ctx->setFont(fontSmall());
            ctx->drawString(tr(Str::no_meters), r, kCenterText);
            setDirty(false);
            return;
        }

        const double slot = (r.getWidth() - 2 * padX) / count_;
        const double barW = std::max(4.0, std::min(slot * 0.62, 34.0));
        SharedPointer<CGradient> g = owned(CGradient::create(0.0, 1.0, t.meterGreen, t.meterGreen));
        if (g) {
            g->addColorStop(0.0, t.meterGreen);
            g->addColorStop(0.70, t.meterGreen);   // about -10 dB
            g->addColorStop(0.84, t.meterYellow);  // about -5 dB
            g->addColorStop(0.97, t.meterRed);
            g->addColorStop(1.0, t.meterRed);
        }
        for (int i = 0; i < count_; ++i) {
            const auto k = static_cast<size_t>(i);
            const double x = r.left + padX + slot * i + (slot - barW) / 2;
            const CRect slotR(x, top, x + barW, bottom);
            fillRound(ctx, slotR, 2, t.meterSlot, CColor(0, 0, 0, 0));
            const float v = values_[k];
            const double db = v > 1e-6f ? 20.0 * std::log10(v) : -120.0;
            if (db > -60.0 && g) {
                CRect bar(x, yOf(db), x + barW, bottom);
                SharedPointer<CGraphicsPath> p = owned(ctx->createRoundRectGraphicsPath(bar, 2));
                if (p) ctx->fillLinearGradient(p, *g, CPoint(x, bottom), CPoint(x, top), false);
                if (t.meterSegments && withScale_) {
                    ctx->setFrameColor(t.meterBack);
                    ctx->setLineWidth(1);
                    for (double y = bottom - 3.5; y > bar.top; y -= 4)
                        ctx->drawLine(CPoint(x, y), CPoint(x + barW, y));
                }
            }
            const double pdb = peak_[k] > 1e-6f ? 20.0 * std::log10(peak_[k]) : -120.0;
            if (pdb > -60.0) {
                const double y = yOf(pdb);
                ctx->setFillColor(pdb > -3 ? t.meterRed : (pdb > -12 ? t.meterYellow : t.meterGreen));
                ctx->drawRect(CRect(x, y - 1.5, x + barW, y + 1), kDrawFilled);
            }
            if (k < labels_.size() && (slot >= 16 || i % 2 == 0)) {
                ctx->setFontColor(t.meterLabel);
                ctx->setFont(withScale_ ? fontSmall() : fontTiny());
                ctx->drawString(labels_[k].c_str(),
                                CRect(r.left + padX + slot * i - 8, bottom + 4, r.left + padX + slot * (i + 1) + 8, bottom + labelH),
                                kCenterText);
            }
        }
        setDirty(false);
    }

private:
    const Theme* const* theme_;
    bool withScale_ = false;
    std::array<float, kMaxCh> values_{}, peak_{};
    std::array<std::chrono::steady_clock::time_point, kMaxCh> peakTime_{};
    int count_ = 0;
    std::vector<std::string> labels_;
};

/// Drop-down menu that fills its whole field: the arrow is part of the view, so
/// a click on it opens the menu too. The text stops before the arrow.
class ThemedMenu : public COptionMenu {
public:
    static constexpr double kArrowWidth = 28, kTextInset = 10;

    ThemedMenu(const CRect& r, IControlListener* l, int32_t tag, const Theme* const* theme)
        : COptionMenu(r, l, tag), theme_(theme) {}

    /// Room for the text of an entry.
    double textWidth() const { return getWidth() - kTextInset - kArrowWidth; }

    void draw(CDrawContext* ctx) override {
        const Theme& t = **theme_;
        const CRect r = getViewSize();
        ctx->setDrawMode(kAntiAliasing | kNonIntegralMode);
        fillRound(ctx, r, 6, t.field, t.fieldBorder);
        chevron(ctx, r, t.chevron);
        if (CMenuItem* item = getCurrent()) {
            const CRect text(r.left + kTextInset, r.top, r.right - kArrowWidth, r.bottom);
            const UTF8String shown =
                CDrawMethods::createTruncatedText(CDrawMethods::kTextTruncateTail, item->getTitle(), getFont(), text.getWidth());
            ctx->setFont(getFont());
            ctx->setFontColor(getFontColor());
            ctx->drawString((shown.empty() ? item->getTitle() : shown).getPlatformString(), text, kLeftText);
        }
        setDirty(false);
    }

private:
    const Theme* const* theme_;
};

/// A number that is read as text ("-6.0 dB") and typed as a number: a double
/// click opens the edition. The listener is called only if the text changed.
class ValueEdit : public CTextEdit {
public:
    ValueEdit(const CRect& r, IControlListener* l, int32_t tag) : CTextEdit(r, l, tag, "") {
        setStyle(static_cast<int32_t>(CParamDisplay::kNoFrame) | static_cast<int32_t>(CTextEdit::kDoubleClickStyle));
        setTransparency(true);
        setHoriAlign(kLeftText);
        setFont(fontSmall());
    }

    bool isEditing() const { return editing_; }
    /// `shown` is the formatted text, `typed` what the user starts from.
    void setValueText(const std::string& shown, const std::string& typed) {
        if (editing_) return;
        shown_ = shown;
        typed_ = typed;
        setText(shown_.c_str());
    }

    void takeFocus() override {
        if (!editing_) {
            setText(typed_.c_str());  // before `editing_`: valueChanged() must see an edition
            editing_ = true;
        }
        CTextEdit::takeFocus();
    }
    void looseFocus() override {
        CBaseObjectGuard guard(this);
        CTextEdit::looseFocus();  // reports the text with valueChanged()
        editing_ = false;
        setText(shown_.c_str());          // the editor shows the new value on its next update
    }
    void valueChanged() override {
        if (editing_ && getText().getString() != typed_) CTextEdit::valueChanged();
    }

private:
    std::string shown_, typed_;
    bool editing_ = false;
};

/// The author's mark: badge and name. `badge` comes from authorBadge() and can
/// be null; then only the name is drawn.
class AuthorMarkView : public CView {
public:
    static constexpr double kBadge = 46;

    AuthorMarkView(const CRect& r, SharedPointer<CBitmap> badge, const Theme* const* theme)
        : CView(r), badge_(std::move(badge)), theme_(theme) {
        setMouseEnabled(false);
    }

    void draw(CDrawContext* ctx) override {
        const CRect r = getViewSize();
        ctx->setDrawMode(kAntiAliasing | kNonIntegralMode);
        double textRight = r.right;
        if (badge_) {
            const double top = std::floor(r.getCenter().y - kBadge / 2);
            badge_->draw(ctx, CRect(r.right - kBadge, top, r.right, top + kBadge));
            textRight -= kBadge + 10;
        }
        ctx->setFont(fontAuthor());
        ctx->setFontColor((*theme_)->dim);
        ctx->drawString("MAYOR BOOMER", CRect(r.left, r.top, textRight, r.bottom), kRightText);
        setDirty(false);
    }

private:
    static const SharedPointer<CFontDesc>& fontAuthor() { static auto f = font(12, kBoldFace); return f; }
    SharedPointer<CBitmap> badge_;
    const Theme* const* theme_;
};

/// Badge embedded in the binary (resources/mayor_boomer_*.png).
SharedPointer<CBitmap> authorBadge();

/// The 32 channels of the OMT source: who fills each one. In shared mode a
/// click chooses this track's first channel.
class ChannelMapView : public CControl {
public:
    ChannelMapView(const CRect& r, IControlListener* l, int32_t tag, const Theme* const* theme)
        : CControl(r, l, tag), theme_(theme) {
        setMax(static_cast<float>(kMaxCh - 1));
    }

    void setMap(const std::array<unsigned char, kMaxCh>& map, bool clickable) {
        if (map == map_ && clickable == clickable_) return;
        map_ = map;
        clickable_ = clickable;
        invalid();
    }

    void draw(CDrawContext* ctx) override {
        const Theme& t = **theme_;
        ctx->setDrawMode(kAntiAliasing | kNonIntegralMode);
        const CRect r = getViewSize();
        const double w = r.getWidth() / kMaxCh;
        ctx->setFont(fontTiny());
        for (int i = 0; i < kMaxCh; ++i) {
            const CRect cell(r.left + w * i + 1, r.top, r.left + w * (i + 1) - 1, r.bottom);
            CColor fill = t.field, text = t.dim;
            switch (map_[static_cast<size_t>(i)]) {
                case kChMine: fill = CColor(40, 132, 232); text = CColor(255, 255, 255); break;
                case kChOther: fill = t.dark ? CColor(84, 108, 128) : CColor(168, 182, 196); text = t.dark ? CColor(240, 245, 250) : CColor(30, 42, 54); break;
                case kChOverlap: fill = CColor(214, 84, 44); text = CColor(255, 255, 255); break;
                default: break;
            }
            fillRound(ctx, cell, 3, fill, t.fieldBorder);
            ctx->setFontColor(text);
            ctx->drawString(std::to_string(i + 1).c_str(), cell, kCenterText);
        }
        setDirty(false);
    }

    void onMouseDownEvent(MouseDownEvent& event) override {
        if (!clickable_ || !event.buttonState.isLeft()) return;
        const CRect r = getViewSize();
        const int i = static_cast<int>((event.mousePosition.x - r.left) * kMaxCh / r.getWidth());
        setValue(static_cast<float>(std::clamp(i, 0, kMaxCh - 1)));
        valueChanged();
        event.consumed = true;
    }
    CLASS_METHODS(ChannelMapView, CControl)

private:
    const Theme* const* theme_;
    std::array<unsigned char, kMaxCh> map_{};
    bool clickable_ = false;
};

}  // namespace omtui
