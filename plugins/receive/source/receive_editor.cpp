// SPDX-License-Identifier: MIT
#include "receive_editor.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>

#include "omtaudio/omtaudio.h"
#include "public.sdk/source/vst/utility/stringconvert.h"
#include "receive_controller.h"
#include "receive_ids.h"
#include "vstgui/lib/cdrawcontext.h"
#include "vstgui/lib/cframe.h"
#include "vstgui/lib/cgradient.h"
#include "vstgui/lib/cgraphicspath.h"
#include "vstgui/lib/cvstguitimer.h"
#include "vstgui/lib/controls/cbuttons.h"
#include "vstgui/lib/controls/coptionmenu.h"
#include "vstgui/lib/controls/cslider.h"
#include "vstgui/lib/controls/ctextedit.h"
#include "vstgui/lib/controls/ctextlabel.h"
#include "vstgui/lib/events.h"

namespace omtreceive {

using namespace VSTGUI;
using Steinberg::Vst::ParamID;

namespace {

constexpr int kWidth = 760;
constexpr int kHeight = 600;

constexpr int kTagSourceMenu = 1000;
constexpr int kTagRefresh = 1001;
constexpr int kTagAddress = 1002;
constexpr int kTagTheme = 1003;

// Label roles (colour and font).
enum { kRoleLabel = 0, kRoleText, kRoleDim, kRoleTitle, kRoleStatus, kRoleWarn };

// Status box kinds.
enum { kStatusNeutral = 0, kStatusGood, kStatusPending, kStatusBad };

// ----- layout (see the designs in "INTERFAZ VISUAL")
const CRect kCard(10, 10, kWidth - 10, kHeight - 10);
constexpr double kHeaderBottom = 72;
const CRect kInner(22, 84, kWidth - 22, kHeight - 22);
constexpr double kX0 = 40, kFieldX = 130, kX1 = kWidth - 40;
const CRect kStatusBox(kX0, 174, kX1, 250);
const CRect kWarnBox(kX0, 258, kX1, 286);
const CRect kMeterBox(kX0, 432, kX1, kHeight - 32);

SharedPointer<CFontDesc> font(double size, int32_t style = 0) {
    return makeOwned<CFontDesc>(kSystemFont->getName(), size, style);
}
const SharedPointer<CFontDesc>& fontTitle() { static auto f = font(21, kBoldFace); return f; }
const SharedPointer<CFontDesc>& fontLabel() { static auto f = font(14); return f; }
const SharedPointer<CFontDesc>& fontField() { static auto f = font(13); return f; }
const SharedPointer<CFontDesc>& fontSmall() { static auto f = font(12); return f; }
const SharedPointer<CFontDesc>& fontTiny() { static auto f = font(10); return f; }

const char* stateName(int s) {
    switch (s) {
        case 0: return "Unavailable";
        case 1: return "Connecting";
        case 2: return "Connected";
        case 3: return "No signal";
        default: return "?";
    }
}

std::string fmt(const char* f, double v) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), f, v);
    return buf;
}

void fillRound(CDrawContext* ctx, const CRect& r, double radius, const CColor& fill, const CColor& border,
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

void fillGradient(CDrawContext* ctx, const CRect& r, double radius, const CColor& a, const CColor& b,
                  const CPoint& from, const CPoint& to) {
    SharedPointer<CGraphicsPath> path = owned(ctx->createRoundRectGraphicsPath(r, radius));
    SharedPointer<CGradient> g = owned(CGradient::create(0.0, 1.0, a, b));
    if (path && g) ctx->fillLinearGradient(path, *g, from, to, false);
}

void chevron(CDrawContext* ctx, const CRect& field, const CColor& c) {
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

}  // namespace

// The custom views below read the active theme through a pointer owned by the
// editor (ReceiveEditor::activeTheme_), so a theme switch is just a redraw.

// ------------------------------------------------------------- background --
class BackgroundView : public CView {
public:
    BackgroundView(const CRect& r, const Theme* const* theme) : CView(r), theme_(theme) { setMouseEnabled(false); }

    void addField(const CRect& r, bool withChevron) { fields_.push_back({r, withChevron}); }
    void setStatusKind(int k) { if (k != statusKind_) { statusKind_ = k; invalidRect(kStatusBox); } }
    void setWarning(bool w) { if (w != warning_) { warning_ = w; invalidRect(kWarnBox); } }

    void draw(CDrawContext* ctx) override {
        const Theme& t = **theme_;
        const CRect all = getViewSize();
        ctx->setDrawMode(kAntiAliasing | kNonIntegralMode);
        fillGradient(ctx, all, 0, t.bgTop, t.bgBottom, all.getTopLeft(), all.getBottomLeft());
        // outer card + header
        fillRound(ctx, kCard, 14, t.card, t.cardBorder);
        ctx->setFrameColor(t.cardBorder);
        ctx->setLineWidth(1);
        ctx->drawLine(CPoint(kCard.left + 1, kHeaderBottom), CPoint(kCard.right - 1, kHeaderBottom));
        if (t.inner.alpha > 0) fillRound(ctx, kInner, 10, t.inner, t.innerBorder);
        // fields
        for (const auto& f : fields_) {
            fillRound(ctx, f.rect, 6, t.field, t.fieldBorder);
            if (f.chevron) chevron(ctx, f.rect, t.chevron);
        }
        // status box
        CColor fill = t.statusFill, border = t.statusBorder;
        if (statusKind_ == kStatusGood && !t.dark) {
            fill = t.goodFill;
            border = t.goodBorder;
        }
        fillRound(ctx, kStatusBox, 8, fill, border);
        if (warning_) fillRound(ctx, kWarnBox, 6, t.warnFill, t.warnBorder);
        if (!t.dark) {  // thin separator above the controls, as in the light design
            ctx->setFrameColor(t.innerBorder);
            ctx->drawLine(CPoint(kX0, 292), CPoint(kX1, 292));
        }
        setDirty(false);
    }

private:
    struct Field { CRect rect; bool chevron; };
    const Theme* const* theme_;
    std::vector<Field> fields_;
    int statusKind_ = kStatusNeutral;
    bool warning_ = false;
};

// ------------------------------------------------------------------- logo --
// OMT logo: a slightly tall elliptical ring in four quadrants (navy top-left,
// sky-blue top-right, blue bottom-left, mid-blue bottom-right) with a small
// cut at the top between the navy and the sky-blue part. Proportions and
// colours measured from the reference images in "INTERFAZ VISUAL"; it is the
// same in both themes.
class LogoView : public CView {
public:
    explicit LogoView(const CRect& r) : CView(r) { setMouseEnabled(false); }

    void draw(CDrawContext* ctx) override {
        ctx->setDrawMode(kAntiAliasing | kNonIntegralMode);
        const CRect v = getViewSize();
        const double H = v.getHeight() - 2, W = H * 0.78;
        const double cx = v.getCenter().x, cy = v.getCenter().y;
        // inner hole: ~44 % of the width, ~58 % of the height, a little above centre
        const double ow = W / 2, oh = H / 2, iw = W * 0.22, ih = H * 0.29, icy = cy - H * 0.01;
        // Screen angles in degrees: 0 = right, 90 = down (y grows downwards).
        struct Seg { double a0, a1; CColor c; };
        const Seg segs[] = {
            {0, 90, CColor(0x3A, 0x9A, 0xD8)},     // bottom right
            {90, 180, CColor(0x02, 0x70, 0xB6)},   // bottom left
            {180, 279, CColor(0x0E, 0x3D, 0x5B)},  // top left (navy), passes the top a little
            {284, 360, CColor(0x6E, 0xB8, 0xEE)},  // top right (sky), cut at the top
        };
        constexpr double kRad = 3.14159265358979323846 / 180.0;
        for (const Seg& s : segs) {
            SharedPointer<CGraphicsPath> p = owned(ctx->createGraphicsPath());
            if (!p) continue;
            constexpr int n = 24;
            for (int k = 0; k <= n; ++k) {
                const double a = (s.a0 + (s.a1 - s.a0) * k / n) * kRad;
                const CPoint pt(cx + ow * std::cos(a), cy + oh * std::sin(a));
                if (k == 0) p->beginSubpath(pt); else p->addLine(pt);
            }
            for (int k = n; k >= 0; --k) {
                const double a = (s.a0 + (s.a1 - s.a0) * k / n) * kRad;
                p->addLine(CPoint(cx + iw * std::cos(a), icy + ih * std::sin(a)));
            }
            p->closeSubpath();
            ctx->setFillColor(s.c);
            ctx->drawGraphicsPath(p, CDrawContext::kPathFilled);
        }
        setDirty(false);
    }
};

// ------------------------------------------------------- theme toggle ----
class ThemeButton : public CControl {
public:
    ThemeButton(const CRect& r, IControlListener* l, const Theme* const* theme) : CControl(r, l, kTagTheme), theme_(theme) {}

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

// ----------------------------------------------------------------- slider --
class ThemedSlider : public CSlider {
public:
    ThemedSlider(const CRect& r, IControlListener* l, int32_t tag, const Theme* const* theme)
        : CSlider(r, l, tag, 0, static_cast<int32_t>(r.getWidth()), nullptr, nullptr), theme_(theme) {}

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

// ----------------------------------------------------------------- meters --
class MeterView : public CView {
public:
    MeterView(const CRect& r, const Theme* const* theme) : CView(r), theme_(theme) { setMouseEnabled(false); }

    void setStyle(bool withScale) { withScale_ = withScale; }

    void setData(const float* values, int count, std::vector<std::string> labels) {
        count = std::clamp(count, 0, kMaxSourceChannels);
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
            ctx->drawString("No meters", r, kCenterText);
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
    std::array<float, kMaxSourceChannels> values_{}, peak_{};
    std::array<std::chrono::steady_clock::time_point, kMaxSourceChannels> peakTime_{};
    int count_ = 0;
    std::vector<std::string> labels_;
};

// ----------------------------------------------------------------- editor --
namespace {
Steinberg::ViewRect* editorSize() {
    static Steinberg::ViewRect size(0, 0, kWidth, kHeight);
    return &size;  // EditorView copies it
}
}  // namespace

ReceiveEditor::ReceiveEditor(ReceiveController* controller) : VSTGUIEditor(controller, editorSize()) {}

ReceiveController* ReceiveEditor::ctrl() const { return static_cast<ReceiveController*>(getController()); }

const Theme& ReceiveEditor::theme() const { return themeFor(ctrl() ? ctrl()->theme() : 0); }

CTextLabel* ReceiveEditor::addLabel(const CRect& r, const char* text, int role) {
    auto* l = new CTextLabel(r, text);
    l->setHoriAlign(kLeftText);
    l->setTransparency(true);
    l->setStyle(CParamDisplay::kNoFrame);
    l->setFont(role == kRoleLabel ? fontLabel() : role == kRoleTitle ? fontTitle() : fontSmall());
    frame->addView(l);
    labels_.emplace_back(l, role);
    return l;
}

COptionMenu* ReceiveEditor::addMenu(const CRect& r, int tag, const std::vector<std::string>& items) {
    background_->addField(r, true);
    CRect inner = r;
    inner.inset(2, 2);
    inner.right -= 24;  // chevron area
    auto* m = new COptionMenu(inner, this, tag);
    for (const auto& s : items) m->addEntry(s.c_str());
    m->setStyle(CParamDisplay::kNoFrame);
    m->setTransparency(true);
    m->setFont(fontField());
    m->setHoriAlign(kLeftText);
    m->setTextInset(CPoint(8, 0));
    frame->addView(m);
    fields_.push_back(m);
    return m;
}

bool PLUGIN_API ReceiveEditor::open(void* parent, const PlatformType& platformType) {
    if (frame || !createFrame()) return false;
    frame->open(parent, platformType);
    updateNow();
    timer_ = makeOwned<CVSTGUITimer>([this](CVSTGUITimer*) { onTimer(); }, 50);
    return true;
}

void ReceiveEditor::updateNow() {
    refreshSources(true);
    syncParamControls();
    if (ctrl()) ctrl()->requestStatus();
    updateStatusText();
}

bool ReceiveEditor::createFrame() {
    ReceiveController* c = ctrl();
    if (!c || frame) return false;
    const bool insert = c->variant() == Variant::Insert;
    labels_.clear();
    fields_.clear();
    paramControls_.clear();
    statusKind_ = -1;

    activeTheme_ = &theme();
    frame = new CFrame(CRect(0, 0, kWidth, kHeight), this);
    background_ = new BackgroundView(CRect(0, 0, kWidth, kHeight), &activeTheme_);
    frame->addView(background_);

    // ---- header
    logo_ = new LogoView(CRect(26, 23, 60, 57));
    frame->addView(logo_);
    title_ = addLabel(CRect(68, 22, 380, 58), insert ? kInsertName : kMultiName, kRoleTitle);
    addLabel(CRect(380, 28, 690, 52),
             insert ? "Insert: replace or mix this track with 1-2 OMT channels"
                    : "Multi-output: up to 32 OMT channels on separate buses",
             kRoleDim)
        ->setHoriAlign(kRightText);
    themeButton_ = new ThemeButton(CRect(702, 26, 734, 56), this, &activeTheme_);
    themeButton_->setTooltipText("Switch dark / light theme");
    frame->addView(themeButton_);

    // ---- source
    addLabel(CRect(kX0, 96, kFieldX - 4, 124), "Source", kRoleLabel);
    sourceMenu_ = addMenu(CRect(kFieldX, 96, 570, 124), kTagSourceMenu, {"(none)"});
    refresh_ = new CTextButton(CRect(582, 96, 690, 124), this, kTagRefresh, "Refresh");
    refresh_->setFont(fontField());
    refresh_->setRoundRadius(6);
    frame->addView(refresh_);

    addLabel(CRect(kX0, 134, kFieldX - 4, 162), "Address", kRoleLabel);
    const CRect addr(kFieldX, 134, 570, 162);
    background_->addField(addr, false);
    CRect addrInner = addr;
    addrInner.inset(3, 3);
    addressEdit_ = new CTextEdit(addrInner, this, kTagAddress, "");
    addressEdit_->setStyle(CParamDisplay::kNoFrame);
    addressEdit_->setFont(fontField());
    addressEdit_->setHoriAlign(kLeftText);
    addressEdit_->setTextInset(CPoint(7, 0));
    addressEdit_->setPlaceholderString("HOST (Name) or omt://host:port, then Enter");
    frame->addView(addressEdit_);
    fields_.push_back(addressEdit_);
    addLabel(CRect(582, 134, kX1, 162), "manual entry", kRoleDim);

    // ---- status
    status1_ = addLabel(CRect(kX0 + 14, 180, kX1 - 14, 203), "", kRoleStatus);
    status1_->setFont(fontLabel());
    status2_ = addLabel(CRect(kX0 + 14, 204, kX1 - 14, 224), "", kRoleText);
    status3_ = addLabel(CRect(kX0 + 14, 225, kX1 - 14, 245), "", kRoleDim);
    warning_ = addLabel(CRect(kWarnBox.left + 12, kWarnBox.top, kWarnBox.right - 12, kWarnBox.bottom), "", kRoleWarn);
    warning_->setFont(fontField());

    // ---- common controls
    auto addSlider = [&](const CRect& r, ParamID id) {
        auto* s = new ThemedSlider(r, this, static_cast<int32_t>(id), &activeTheme_);
        frame->addView(s);
        paramControls_[static_cast<int>(id)] = s;
        return s;
    };
    addLabel(CRect(kX0, 298, kFieldX - 4, 322), "Gain", kRoleLabel);
    addSlider(CRect(kFieldX, 300, 420, 320), kParamGain);
    gainValue_ = addLabel(CRect(430, 298, 520, 322), "", kRoleText);
    mute_ = new CCheckBox(CRect(540, 298, 650, 322), this, kParamMute, "Mute");
    mute_->setFont(fontField());
    frame->addView(mute_);
    paramControls_[kParamMute] = mute_;

    addLabel(CRect(kX0, 330, kFieldX - 4, 354), "Latency", kRoleLabel);
    addSlider(CRect(kFieldX, 332, 420, 352), kParamLatency);
    latencyValue_ = addLabel(CRect(430, 330, kX1, 354), "", kRoleText);

    // ---- variant-specific mapping
    std::vector<std::string> channels;
    for (int i = 1; i <= kMaxSourceChannels; ++i) channels.push_back("ch " + std::to_string(i));
    const double y0 = 366, y1 = 394;
    if (insert) {
        addLabel(CRect(kX0, y0, kFieldX - 4, y1), "Mode", kRoleLabel);
        paramControls_[kParamInsertMode] =
            addMenu(CRect(kFieldX, y0, 286, y1), kParamInsertMode, {"Replace track", "Mix with track"});
        addLabel(CRect(298, y0, 376, y1), "Channels", kRoleLabel);
        paramControls_[kParamChannelCount] = addMenu(CRect(378, y0, 484, y1), kParamChannelCount, {"1 (mono)", "2 (stereo)"});
        addLabel(CRect(496, y0, 528, y1), "L/M", kRoleLabel);
        paramControls_[kParamSourceLeft] = addMenu(CRect(530, y0, 610, y1), kParamSourceLeft, channels);
        addLabel(CRect(622, y0, 636, y1), "R", kRoleLabel);
        paramControls_[kParamSourceRight] = addMenu(CRect(638, y0, kX1, y1), kParamSourceRight, channels);
    } else {
        std::vector<std::string> layouts;
        for (const Layout& l : kLayouts) layouts.emplace_back(l.name);
        addLabel(CRect(kX0, y0, kFieldX - 4, y1), "Outputs", kRoleLabel);
        paramControls_[kParamLayout] = addMenu(CRect(kFieldX, y0, 330, y1), kParamLayout, layouts);
        addLabel(CRect(346, y0, 450, y1), "First channel", kRoleLabel);
        paramControls_[kParamFirstChannel] = addMenu(CRect(454, y0, 560, y1), kParamFirstChannel, channels);
    }
    mapping_ = addLabel(CRect(kX0, 402, kX1, 424), "", kRoleDim);

    // ---- meters
    meters_ = new MeterView(kMeterBox, &activeTheme_);
    meters_->setStyle(insert);
    frame->addView(meters_);

    applyTheme();
    return true;
}

void ReceiveEditor::applyTheme() {
    if (!frame) return;
    activeTheme_ = &theme();
    const Theme& t = *activeTheme_;
    for (auto& [l, role] : labels_) {
        switch (role) {
            case kRoleLabel: l->setFontColor(t.label); break;
            case kRoleText: l->setFontColor(t.text); break;
            case kRoleDim: l->setFontColor(t.dim); break;
            case kRoleTitle: l->setFontColor(t.title); break;
            case kRoleWarn: l->setFontColor(t.warnText); break;
            default: break;  // status line 1: set in updateStatusText
        }
    }
    for (CControl* f : fields_) {
        if (auto* pd = dynamic_cast<CParamDisplay*>(f)) {
            pd->setFontColor(t.fieldText);
            pd->setBackColor(f == addressEdit_ ? t.field : CColor(0, 0, 0, 0));
            pd->setFrameColor(CColor(0, 0, 0, 0));
        }
    }
    if (refresh_) {
        SharedPointer<CGradient> g = owned(CGradient::create(0.0, 1.0, t.buttonTop, t.buttonBottom));
        SharedPointer<CGradient> gh = owned(CGradient::create(0.0, 1.0, t.buttonBottom, t.buttonTop));
        refresh_->setGradient(g);
        refresh_->setGradientHighlighted(gh);
        refresh_->setFrameColor(t.buttonBorder);
        refresh_->setFrameColorHighlighted(t.buttonBorder);
        refresh_->setTextColor(t.buttonText);
        refresh_->setTextColorHighlighted(t.buttonText);
    }
    if (mute_) {
        mute_->setFontColor(t.label);
        mute_->setBoxFillColor(t.field);
        mute_->setBoxFrameColor(t.fieldBorder);
        mute_->setCheckMarkColor(t.dark ? t.accentB : t.accentA);
    }
    if (themeButton_) themeButton_->setValue(t.dark ? 0.f : 1.f);
    statusKind_ = -1;  // recolour status line 1 on the next update
    updateStatusText();
    frame->invalid();
}

void PLUGIN_API ReceiveEditor::close() {
    timer_ = nullptr;
    paramControls_.clear();
    editing_.clear();
    labels_.clear();
    fields_.clear();
    background_ = nullptr;
    logo_ = nullptr;
    themeButton_ = nullptr;
    sourceMenu_ = nullptr;
    addressEdit_ = nullptr;
    refresh_ = nullptr;
    mute_ = nullptr;
    title_ = status1_ = status2_ = status3_ = warning_ = gainValue_ = latencyValue_ = mapping_ = nullptr;
    meters_ = nullptr;
    if (frame) {
        frame->close();
        frame = nullptr;
    }
}

// ------------------------------------------------------------ controls ---
void ReceiveEditor::controlBeginEdit(CControl* control) {
    const int tag = control->getTag();
    if (paramControls_.count(tag) && ctrl()) {
        editing_.insert(tag);
        ctrl()->beginEdit(static_cast<ParamID>(tag));
    }
}

void ReceiveEditor::controlEndEdit(CControl* control) {
    const int tag = control->getTag();
    if (editing_.erase(tag) && ctrl()) ctrl()->endEdit(static_cast<ParamID>(tag));
}

void ReceiveEditor::valueChanged(CControl* control) {
    ReceiveController* c = ctrl();
    if (!c || !control) return;
    const int tag = control->getTag();

    if (tag == kTagTheme) {
        c->setTheme(control->getValue() > 0.5f ? 1 : 0);
        applyTheme();
        return;
    }
    if (tag == kTagSourceMenu) {
        const int idx = static_cast<int>(sourceMenu_->getCurrentIndex());
        if (idx <= 0) c->selectSource("");
        else if (idx - 1 < static_cast<int>(menuSources_.size())) c->selectSource(menuSources_[static_cast<size_t>(idx - 1)]);
        refreshSources(true);
        c->requestStatus();
        updateStatusText();
        return;
    }
    if (tag == kTagRefresh) {
        if (control->getValue() > 0.5f) refreshSources(true);
        return;
    }
    if (tag == kTagAddress) {
        std::string text = addressEdit_->getText().getString();
        while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) text.pop_back();
        while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.erase(text.begin());
        if (!text.empty()) {
            c->selectSource(text);
            addressEdit_->setText("");
            refreshSources(true);
            c->requestStatus();
        }
        return;
    }

    if (!paramControls_.count(tag)) return;
    double norm = control->getValueNormalized();
    if (auto* menu = dynamic_cast<COptionMenu*>(control))
        norm = listNormFromIndex(static_cast<int>(menu->getCurrentIndex()), static_cast<int>(menu->getNbEntries()));
    const bool inGesture = editing_.count(tag) != 0;
    c->editParameter(static_cast<ParamID>(tag), norm, !inGesture);
}

// --------------------------------------------------------------- update ---
void ReceiveEditor::onTimer() {
    ReceiveController* c = ctrl();
    if (!c || !frame) return;
    if (activeTheme_ != &theme()) applyTheme();  // theme restored from the project
    c->requestStatus();  // answered synchronously or on the next tick
    syncParamControls();
    updateStatusText();
    if (++tick_ % 40 == 0) refreshSources(false);  // every 2 s: discovery is non-blocking
}

void ReceiveEditor::refreshSources(bool force) {
    ReceiveController* c = ctrl();
    if (!c || !sourceMenu_) return;
    std::vector<std::string> found = omtaudio::listSources();
    std::sort(found.begin(), found.end());
    const std::string& current = c->source();
    std::vector<std::string> entries = found;
    const bool missing = !current.empty() && std::find(found.begin(), found.end(), current) == found.end();
    if (missing) entries.push_back(current);
    if (!force && entries == menuSources_) return;

    menuSources_ = entries;
    sourceMenu_->removeAllEntry();
    sourceMenu_->addEntry("(none)");
    int currentIndex = 0;
    for (size_t i = 0; i < entries.size(); ++i) {
        std::string label = entries[i];
        if (missing && i + 1 == entries.size()) label += "   (not visible now)";
        sourceMenu_->addEntry(label.c_str());
        if (entries[i] == current) currentIndex = static_cast<int>(i) + 1;
    }
    sourceMenu_->setCurrent(currentIndex);
    sourceMenu_->invalid();
}

void ReceiveEditor::syncParamControls() {
    ReceiveController* c = ctrl();
    if (!c) return;
    for (auto& [id, control] : paramControls_) {
        if (editing_.count(id)) continue;
        const double norm = c->getParamNormalized(static_cast<ParamID>(id));
        if (auto* menu = dynamic_cast<COptionMenu*>(control)) {
            const int idx = listIndexFromNorm(norm, static_cast<int>(menu->getNbEntries()));
            if (menu->getCurrentIndex() != idx) {
                menu->setCurrent(idx);
                menu->invalid();
            }
        } else if (std::fabs(control->getValueNormalized() - norm) > 1e-6) {
            control->setValueNormalized(static_cast<float>(norm));
            control->invalid();
        }
    }

    auto paramText = [&](ParamID id) {
        Steinberg::Vst::String128 s{};
        c->getParamStringByValue(id, c->getParamNormalized(id), s);
        return Steinberg::Vst::StringConvert::convert(s);
    };
    if (gainValue_) gainValue_->setText((paramText(kParamGain) + " dB").c_str());

    if (c->variant() == Variant::Insert) {
        const int count = listIndexFromNorm(c->getParamNormalized(kParamChannelCount), 2) + 1;
        if (auto* right = paramControls_.count(kParamSourceRight) ? paramControls_[kParamSourceRight] : nullptr) {
            right->setMouseEnabled(count == 2);
            right->setAlphaValue(count == 2 ? 1.0f : 0.35f);
        }
        const int l = listIndexFromNorm(c->getParamNormalized(kParamSourceLeft), kMaxSourceChannels) + 1;
        const int r = listIndexFromNorm(c->getParamNormalized(kParamSourceRight), kMaxSourceChannels) + 1;
        const bool mix = listIndexFromNorm(c->getParamNormalized(kParamInsertMode), 2) == 1;
        std::string text = count == 2 ? "Track L <- source ch " + std::to_string(l) + ", track R <- source ch " + std::to_string(r)
                                      : "Track L+R <- source ch " + std::to_string(l);
        text += mix ? "  (added to the track audio)" : "  (track audio replaced)";
        if (mapping_) mapping_->setText(text.c_str());
    } else {
        const Layout& lay = kLayouts[listIndexFromNorm(c->getParamNormalized(kParamLayout), kNumLayouts)];
        const int first = listIndexFromNorm(c->getParamNormalized(kParamFirstChannel), kMaxSourceChannels);
        auto range = [&](int b) {
            const int a = first + b * lay.width + 1;
            if (a > kMaxSourceChannels) return std::string("-");
            if (lay.width == 1 || a == kMaxSourceChannels) return std::to_string(a);
            return std::to_string(a) + "-" + std::to_string(a + 1);
        };
        std::string text = "Bus 1 = ch " + range(0);
        if (lay.buses > 1) text += ", bus 2 = ch " + range(1);
        if (lay.buses > 2) text += ", ... bus " + std::to_string(lay.buses) + " = ch " + range(lay.buses - 1);
        text += ".  Enable the extra outputs in your DAW (bus 1 is the main output).";
        if (mapping_) mapping_->setText(text.c_str());
    }
}

void ReceiveEditor::updateStatusText() {
    ReceiveController* c = ctrl();
    if (!c || !status1_ || !activeTheme_) return;
    const Theme& t = *activeTheme_;
    const UiStatus& s = c->status();
    if (latencyValue_) {
        std::string txt = fmt("target %.0f ms", latencyMsFromNorm(c->getParamNormalized(kParamLatency)));
        if (s.valid && s.hasSource && s.state == 2) txt += fmt("   |   measured %.1f ms", s.bufferedMs);
        latencyValue_->setText(txt.c_str());
    }

    static const char* kDot = "  \xE2\x80\xA2  ";  // bullet
    std::string l1, l2, l3, warn;
    int kind = kStatusNeutral;
    if (!s.valid) {
        l1 = "Waiting for the audio engine...";
    } else if (!s.hasSource) {
        l1 = "Not connected";
        warn = "Select an OMT source (or type an address) to start receiving.";
    } else {
        l1 = std::string(stateName(s.state)) + kDot + s.source;
        kind = s.state == 2 ? kStatusGood : (s.state == 1 ? kStatusPending : kStatusBad);
        if (s.channels > 0) l1 += kDot + std::to_string(s.channels) + " ch @ " + fmt("%.0f Hz", s.sourceRate);
        l2 = fmt("Latency %.1f ms", s.bufferedMs) + fmt(" (target %.0f)", s.targetMs) +
             fmt("     drift %+.1f ppm", s.driftPpm) + "     underruns " + std::to_string(s.underruns) +
             "     resyncs " + std::to_string(s.resyncs) + fmt("     host %.0f Hz", s.hostRate);
        l3 = "Connection shared by " + std::to_string(s.users) + (s.users == 1 ? " instance" : " instances") +
             kDot + (s.hostTimeAligned ? "aligned by host time" : "aligned by processing order") + kDot +
             "timeline jumps " + std::to_string(s.jumps);
        if (s.state == 3) warn = "No signal from the source: the sender stopped or the network dropped. Retrying...";
        if (s.state == 0) warn = "Connection unavailable.";
    }
    if (s.valid) {
        if (!l3.empty()) l3 += kDot;
        l3 += s.backend.empty() ? std::string("backend ?") : s.backend;
        if (!s.backendOk)
            warn = "libomt not available" + (s.backendError.empty() ? std::string(".") : ": " + s.backendError);
        if (s.offline)
            warn = "Offline render detected: OMT is a live stream. Render/freeze in real time, or the audio will have gaps.";
    }
    status1_->setText(l1.c_str());
    if (kind != statusKind_) {
        statusKind_ = kind;
        status1_->setFontColor(kind == kStatusGood ? t.goodText
                                                   : kind == kStatusPending ? t.pendingText
                                                                            : kind == kStatusBad ? t.badText : t.dim);
        if (background_) background_->setStatusKind(kind);
    }
    status2_->setText(l2.c_str());
    status3_->setText(l3.c_str());
    warning_->setText(warn.c_str());
    if (background_) background_->setWarning(!warn.empty());

    if (meters_) {
        std::vector<std::string> labels;
        int count = s.valid ? s.meterCount : 0;
        if (c->variant() == Variant::Insert) {
            const int chCount = listIndexFromNorm(c->getParamNormalized(kParamChannelCount), 2) + 1;
            if (count == 0) count = chCount;
            const int l = listIndexFromNorm(c->getParamNormalized(kParamSourceLeft), kMaxSourceChannels) + 1;
            const int r = listIndexFromNorm(c->getParamNormalized(kParamSourceRight), kMaxSourceChannels) + 1;
            labels.push_back("ch " + std::to_string(l));
            if (count > 1) labels.push_back("ch " + std::to_string(r));
        } else {
            const int first = listIndexFromNorm(c->getParamNormalized(kParamFirstChannel), kMaxSourceChannels);
            const Layout& lay = kLayouts[listIndexFromNorm(c->getParamNormalized(kParamLayout), kNumLayouts)];
            if (count == 0) count = std::min(kMaxSourceChannels, lay.buses * lay.width);
            for (int i = 0; i < count; ++i)
                labels.push_back(first + i < kMaxSourceChannels ? std::to_string(first + i + 1) : "-");
        }
        meters_->setData(s.meters.data(), count, std::move(labels));
    }
}

}  // namespace omtreceive
