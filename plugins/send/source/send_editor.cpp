// SPDX-License-Identifier: MIT
#include "send_editor.h"

#include "public.sdk/source/vst/utility/stringconvert.h"
#include "send_controller.h"
#include "send_widgets.h"
#include "vstgui/lib/cframe.h"
#include "vstgui/lib/cvstguitimer.h"
#include "vstgui/lib/controls/cbuttons.h"
#include "vstgui/lib/controls/coptionmenu.h"
#include "vstgui/lib/controls/ctextedit.h"
#include "vstgui/lib/controls/ctextlabel.h"

namespace omtsend {

using Steinberg::Vst::ParamID;

namespace {

constexpr int kWidth = 760;
constexpr int kHeight = 600;

enum { kTagTheme = 1000, kTagName, kTagAutoName, kTagNextFree, kTagMap };
enum { kRoleLabel = 0, kRoleText, kRoleDim, kRoleTitle, kRoleStatus, kRoleWarn };
enum { kStatusNeutral = 0, kStatusGood, kStatusPending, kStatusBad };

// Same grid as OMT Receive.
const CRect kCard(10, 10, kWidth - 10, kHeight - 10);
constexpr double kHeaderBottom = 72;
const CRect kInner(22, 84, kWidth - 22, kHeight - 22);
constexpr double kX0 = 40, kFieldX = 130, kX1 = kWidth - 40;
const CRect kStatusBox(kX0, 174, kX1, 250);
const CRect kWarnBox(kX0, 258, kX1, 286);
const CRect kMeterBox(kX0, 432, kX1, kHeight - 32);

/// "3" or "3-4" for 0-based first.
std::string range(int first, int count) {
    return count <= 1 ? std::to_string(first + 1) : std::to_string(first + 1) + "-" + std::to_string(first + count);
}

Steinberg::ViewRect* editorSize() {
    static Steinberg::ViewRect size(0, 0, kWidth, kHeight);
    return &size;  // EditorView copies it
}

}  // namespace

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
        fillRound(ctx, kCard, 14, t.card, t.cardBorder);
        ctx->setFrameColor(t.cardBorder);
        ctx->setLineWidth(1);
        ctx->drawLine(CPoint(kCard.left + 1, kHeaderBottom), CPoint(kCard.right - 1, kHeaderBottom));
        if (t.inner.alpha > 0) fillRound(ctx, kInner, 10, t.inner, t.innerBorder);
        for (const auto& f : fields_) {
            fillRound(ctx, f.rect, 6, t.field, t.fieldBorder);
            if (f.chevron) chevron(ctx, f.rect, t.chevron);
        }
        const bool good = statusKind_ == kStatusGood && !t.dark;
        fillRound(ctx, kStatusBox, 8, good ? t.goodFill : t.statusFill, good ? t.goodBorder : t.statusBorder);
        if (warning_) fillRound(ctx, kWarnBox, 6, t.warnFill, t.warnBorder);
        if (!t.dark) {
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

// ----------------------------------------------------------------- editor --
SendEditor::SendEditor(SendController* controller) : VSTGUIEditor(controller, editorSize()) {}

SendController* SendEditor::ctrl() const { return static_cast<SendController*>(getController()); }

const Theme& SendEditor::theme() const { return omtreceive::themeFor(ctrl() ? ctrl()->theme() : 0); }

CTextLabel* SendEditor::addLabel(const CRect& r, const char* text, int role) {
    auto* l = new CTextLabel(r, text);
    l->setHoriAlign(kLeftText);
    l->setTransparency(true);
    l->setStyle(CParamDisplay::kNoFrame);
    l->setFont(role == kRoleLabel ? fontLabel() : role == kRoleTitle ? fontTitle() : fontSmall());
    frame->addView(l);
    labels_.emplace_back(l, role);
    return l;
}

COptionMenu* SendEditor::addMenu(const CRect& r, int tag, const std::vector<std::string>& items) {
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
    paramControls_[tag] = m;
    return m;
}

CTextButton* SendEditor::addButton(const CRect& r, int tag, const char* text) {
    auto* b = new CTextButton(r, this, tag, text);
    b->setFont(fontField());
    b->setRoundRadius(6);
    frame->addView(b);
    buttons_.push_back(b);
    return b;
}

bool PLUGIN_API SendEditor::open(void* parent, const PlatformType& platformType) {
    if (frame || !createFrame()) return false;
    frame->open(parent, platformType);
    updateNow();
    timer_ = makeOwned<CVSTGUITimer>([this](CVSTGUITimer*) { updateNow(); }, 50);
    return true;
}

void SendEditor::updateNow() {
    if (!ctrl() || !frame) return;
    if (activeTheme_ != &theme()) applyTheme();  // theme restored from the project
    ctrl()->requestStatus();                     // answered synchronously or on the next tick
    syncControls();
    updateStatus();
}

bool SendEditor::createFrame() {
    if (!ctrl() || frame) return false;
    labels_.clear();
    fields_.clear();
    buttons_.clear();
    paramControls_.clear();
    statusKind_ = -1;

    activeTheme_ = &theme();
    frame = new CFrame(CRect(0, 0, kWidth, kHeight), this);
    background_ = new BackgroundView(CRect(0, 0, kWidth, kHeight), &activeTheme_);
    frame->addView(background_);

    // ---- header
    frame->addView(new LogoView(CRect(26, 23, 60, 57)));
    addLabel(CRect(68, 22, 300, 58), kName, kRoleTitle);
    addLabel(CRect(300, 28, 690, 52), "Sends this track or mix over OMT. The track audio is not changed.", kRoleDim)
        ->setHoriAlign(kRightText);
    themeButton_ = new ThemeButton(CRect(702, 26, 734, 56), this, kTagTheme, &activeTheme_);
    themeButton_->setTooltipText("Switch dark / light theme");
    frame->addView(themeButton_);

    // ---- source name and mode
    addLabel(CRect(kX0, 96, kFieldX - 4, 124), "Name", kRoleLabel);
    const CRect name(kFieldX, 96, 570, 124);
    background_->addField(name, false);
    CRect nameInner = name;
    nameInner.inset(3, 3);
    nameEdit_ = new CTextEdit(nameInner, this, kTagName, "");
    nameEdit_->setStyle(CParamDisplay::kNoFrame);
    nameEdit_->setFont(fontField());
    nameEdit_->setHoriAlign(kLeftText);
    nameEdit_->setTextInset(CPoint(7, 0));
    frame->addView(nameEdit_);
    fields_.push_back(nameEdit_);
    autoName_ = addButton(CRect(582, 96, kX1, 124), kTagAutoName, "Automatic name");
    autoName_->setTooltipText("Independent: use the track name given by the DAW. Shared: use \"Multitrack\".");

    addLabel(CRect(kX0, 134, kFieldX - 4, 162), "Mode", kRoleLabel);
    addMenu(CRect(kFieldX, 134, 390, 162), kParamMode, {"Independent source", "Shared multichannel source"});
    addLabel(CRect(406, 134, 532, 162), "Plugin channels", kRoleLabel)->setHoriAlign(kRightText);
    std::vector<std::string> layouts;
    for (const BusLayout& l : kBusLayouts) layouts.emplace_back(l.name);
    addMenu(CRect(544, 134, kX1, 162), kParamBusLayout, layouts)
        ->setTooltipText("Channels between the track and the plugin. Change it only if the DAW does not offer all the track channels.");

    // ---- status
    status1_ = addLabel(CRect(kX0 + 14, 180, kX1 - 14, 203), "", kRoleStatus);
    status1_->setFont(fontLabel());
    status2_ = addLabel(CRect(kX0 + 14, 204, kX1 - 14, 224), "", kRoleText);
    status3_ = addLabel(CRect(kX0 + 14, 225, kX1 - 14, 245), "", kRoleDim);
    warning_ = addLabel(CRect(kWarnBox.left + 12, kWarnBox.top, kWarnBox.right - 12, kWarnBox.bottom), "", kRoleWarn);
    warning_->setFont(fontField());

    // ---- level
    addLabel(CRect(kX0, 298, kFieldX - 4, 322), "Send level", kRoleLabel);
    auto* gain = new ThemedSlider(CRect(kFieldX, 300, 420, 320), this, kParamGain, &activeTheme_);
    frame->addView(gain);
    paramControls_[kParamGain] = gain;
    gainValue_ = addLabel(CRect(430, 298, 520, 322), "", kRoleText);
    mute_ = new CCheckBox(CRect(540, 298, kX1, 322), this, kParamMute, "Mute send");
    mute_->setFont(fontField());
    frame->addView(mute_);
    paramControls_[kParamMute] = mute_;

    // ---- channels
    std::vector<std::string> counts{"All track channels", "1 (mono mix)"}, channels;
    for (int i = 2; i <= kMaxCh; ++i) counts.push_back(std::to_string(i));
    for (int i = 1; i <= kMaxCh; ++i) channels.push_back("ch " + std::to_string(i));
    addLabel(CRect(kX0, 332, kFieldX - 4, 360), "Channels", kRoleLabel);
    addMenu(CRect(kFieldX, 332, 310, 360), kParamCount, counts);
    addLabel(CRect(326, 332, 446, 360), "First in source", kRoleLabel)->setHoriAlign(kRightText);
    addMenu(CRect(458, 332, 558, 360), kParamFirstChannel, channels);
    nextFree_ = addButton(CRect(582, 332, kX1, 360), kTagNextFree, "Next free");
    nextFree_->setTooltipText("Use the first channels of the shared source that no other track uses");

    map_ = new ChannelMapView(CRect(kX0, 374, kX1, 396), this, kTagMap, &activeTheme_);
    frame->addView(map_);
    mapping_ = addLabel(CRect(kX0, 402, kX1, 424), "", kRoleDim);

    // ---- meters
    meters_ = new MeterView(kMeterBox, &activeTheme_);
    frame->addView(meters_);

    applyTheme();
    return true;
}

void SendEditor::applyTheme() {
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
            default: break;  // status line 1: set in updateStatus
        }
    }
    for (CControl* f : fields_) {
        if (auto* pd = dynamic_cast<CParamDisplay*>(f)) {
            pd->setFontColor(t.fieldText);
            pd->setBackColor(f == nameEdit_ ? t.field : CColor(0, 0, 0, 0));
            pd->setFrameColor(CColor(0, 0, 0, 0));
        }
    }
    for (CTextButton* b : buttons_) {
        SharedPointer<CGradient> g = owned(CGradient::create(0.0, 1.0, t.buttonTop, t.buttonBottom));
        SharedPointer<CGradient> gh = owned(CGradient::create(0.0, 1.0, t.buttonBottom, t.buttonTop));
        b->setGradient(g);
        b->setGradientHighlighted(gh);
        b->setFrameColor(t.buttonBorder);
        b->setFrameColorHighlighted(t.buttonBorder);
        b->setTextColor(t.buttonText);
        b->setTextColorHighlighted(t.buttonText);
    }
    mute_->setFontColor(t.label);
    mute_->setBoxFillColor(t.field);
    mute_->setBoxFrameColor(t.fieldBorder);
    mute_->setCheckMarkColor(t.dark ? t.accentB : t.accentA);
    themeButton_->setValue(t.dark ? 0.f : 1.f);
    statusKind_ = -1;  // recolour status line 1
    updateStatus();
    frame->invalid();
}

void PLUGIN_API SendEditor::close() {
    timer_ = nullptr;
    // Closing the frame can commit the text edit, so it goes before the rest.
    if (frame) {
        frame->close();
        frame = nullptr;
    }
    paramControls_.clear();
    editing_.clear();
    labels_.clear();
    fields_.clear();
    buttons_.clear();
    background_ = nullptr;
    themeButton_ = nullptr;
    nameEdit_ = nullptr;
    autoName_ = nextFree_ = nullptr;
    mute_ = nullptr;
    status1_ = status2_ = status3_ = warning_ = gainValue_ = mapping_ = nullptr;
    map_ = nullptr;
    meters_ = nullptr;
}

// --------------------------------------------------------------- controls ---
void SendEditor::controlBeginEdit(CControl* control) {
    const int tag = control->getTag();
    if (paramControls_.count(tag) && ctrl()) {
        editing_.insert(tag);
        ctrl()->beginEdit(static_cast<ParamID>(tag));
    }
}

void SendEditor::controlEndEdit(CControl* control) {
    const int tag = control->getTag();
    if (editing_.erase(tag) && ctrl()) ctrl()->endEdit(static_cast<ParamID>(tag));
}

void SendEditor::valueChanged(CControl* control) {
    SendController* c = ctrl();
    if (!c || !control) return;
    const int tag = control->getTag();
    switch (tag) {
        case kTagTheme:
            c->setTheme(control->getValue() > 0.5f ? 1 : 0);
            applyTheme();
            return;
        case kTagName:
            c->setCustomName(nameEdit_->getText().getString());
            return;
        case kTagAutoName:
            if (control->getValue() > 0.5f) c->setCustomName("");
            return;
        case kTagNextFree:
            if (control->getValue() > 0.5f && c->shared())
                if (const int ch = c->nextFreeChannel(); ch >= 0)
                    c->editParameter(kParamFirstChannel, listNormFromIndex(ch, kMaxCh));
            return;
        case kTagMap:
            if (c->shared())
                c->editParameter(kParamFirstChannel, listNormFromIndex(static_cast<int>(control->getValue() + 0.5f), kMaxCh));
            return;
        default: break;
    }
    if (!paramControls_.count(tag)) return;
    double norm = control->getValueNormalized();
    if (auto* menu = dynamic_cast<COptionMenu*>(control))
        norm = listNormFromIndex(static_cast<int>(menu->getCurrentIndex()), static_cast<int>(menu->getNbEntries()));
    c->editParameter(static_cast<ParamID>(tag), norm, editing_.count(tag) == 0);
}

void SendEditor::syncControls() {
    SendController* c = ctrl();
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
    Steinberg::Vst::String128 s{};
    c->getParamStringByValue(kParamGain, c->getParamNormalized(kParamGain), s);
    gainValue_->setText((Steinberg::Vst::StringConvert::convert(s) + " dB").c_str());

    const bool shared = c->shared();
    if (frame->getFocusView() != nameEdit_) {  // not while the user types
        if (nameEdit_->getText().getString() != c->customName()) nameEdit_->setText(c->customName().c_str());
        const std::string hint = "Automatic: " + c->automaticName();
        if (nameEdit_->getPlaceholderString().getString() != hint) {
            nameEdit_->setPlaceholderString(hint.c_str());
            nameEdit_->invalid();
        }
    }
    auto enable = [](CControl* v, bool on) {
        v->setMouseEnabled(on);
        v->setAlphaValue(on ? 1.0f : 0.35f);
    };
    enable(paramControls_[kParamFirstChannel], shared);
    enable(nextFree_, shared);
    enable(autoName_, !c->customName().empty());
}

// ----------------------------------------------------------------- status ---
void SendEditor::updateStatus() {
    SendController* c = ctrl();
    if (!c || !status1_ || !activeTheme_) return;
    const Theme& t = *activeTheme_;
    const UiStatus& s = c->status();
    const bool shared = c->shared();
    static const char* kDot = "  \xE2\x80\xA2  ";  // bullet

    bool overlap = false;
    for (int i = s.first; i < s.first + s.count; ++i) overlap = overlap || s.map[static_cast<size_t>(i)] == kChOverlap;
    // More channels asked for than fit between the first one and 32.
    const int countIndex = listIndexFromNorm(c->getParamNormalized(kParamCount), kCountEntries);
    const bool cut = s.hasRoute && s.count < std::min(kMaxCh, countIndex == 0 ? s.trackChannels : countIndex);

    std::string l1, l2, l3, warn;
    int kind = kStatusNeutral;
    if (!s.valid) {
        l1 = "Waiting for the audio engine...";
    } else if (!s.hasRoute) {
        l1 = "Ready" + std::string(kDot) + s.wanted;
        l2 = "The source appears on the network when the DAW starts processing this track.";
    } else {
        const std::string address = s.address.empty() ? s.name : s.address;
        const bool sending = s.available && s.running && !s.offline;
        l1 = !s.available ? "Unavailable" : s.offline ? "Paused" : s.running ? "Sending" : "Idle";
        l1 += kDot + address + kDot + std::to_string(s.channels) + " ch @ " + fmt("%.0f Hz", s.outRate > 0 ? s.outRate : s.hostRate);
        kind = !s.available ? kStatusBad : sending ? kStatusGood : kStatusPending;
        // omt_send_connections: a receiver opens one or two connections.
        l2 = s.connections == 0 ? std::string("Receivers: none connected")
                                : "Receivers connected" + std::string(kDot) + std::to_string(s.connections) +
                                      (s.connections == 1 ? " connection" : " connections (up to 2 per receiver)");
        l2 += "     frames sent " + std::to_string(s.frames) + "     dropped " + std::to_string(s.overruns);
        l3 = shared ? "Source shared by " + std::to_string(s.contributors) + (s.contributors == 1 ? " track" : " tracks")
                    : std::string("Independent source");
        l3 += kDot + std::string(s.hostTimeAligned ? "aligned by host time" : "aligned by processing order");
    }
    if (s.valid) {
        if (!l3.empty()) l3 += kDot;
        l3 += s.backend.empty() ? std::string("backend ?") : s.backend;
        // Least to most important; the last one wins.
        if (s.hasRoute && !s.running)
            warn = "The DAW is not processing this track, so nothing is being sent.";
        if (cut)
            warn = "Only " + std::to_string(s.count) + " channels fit: a source has " + std::to_string(kMaxCh) + ". Choose a lower first channel.";
        if (s.hasRoute && s.name != s.wanted)
            warn = "\"" + s.wanted + "\" is already used by another OMT Send. This one is sent as \"" + s.name + "\".";
        if (overlap)
            warn = "Another track also writes to these channels: only one is heard. Press \"Next free\".";
        if (s.offline)
            warn = "Offline render: sending is paused (OMT is live). The rendered audio is not affected.";
        if (!s.backendOk)
            warn = "libomt not available" + (s.backendError.empty() ? std::string(".") : ": " + s.backendError);
    }
    status1_->setText(l1.c_str());
    if (kind != statusKind_) {
        statusKind_ = kind;
        status1_->setFontColor(kind == kStatusGood ? t.goodText : kind == kStatusPending ? t.pendingText
                                                              : kind == kStatusBad ? t.badText : t.dim);
        background_->setStatusKind(kind);
    }
    status2_->setText(l2.c_str());
    status3_->setText(l3.c_str());
    warning_->setText(warn.c_str());
    background_->setWarning(!warn.empty());

    map_->setMap(s.map, shared);
    std::string text;
    if (s.count > 0) {
        const bool mono = countIndex == 1 && s.trackChannels >= 2;
        text = mono ? "Track L+R mix" : "Track ch " + range(0, std::min(s.count, s.trackChannels));
        text += " -> source ch " + range(s.first, s.count);
        if (!mono && s.count > s.trackChannels) text += " (the track has " + std::to_string(s.trackChannels) + ")";
        if (shared) text += ".   Blue: this track. Gray: other tracks. Orange: overlap. Click a channel to start there.";
    }
    mapping_->setText(text.c_str());

    std::vector<std::string> labels;
    for (int i = 0; i < s.count; ++i) labels.push_back(std::to_string(s.first + i + 1));
    meters_->setStyle(s.count <= 2);
    meters_->setData(s.meters.data(), s.count, std::move(labels));
}

}  // namespace omtsend
