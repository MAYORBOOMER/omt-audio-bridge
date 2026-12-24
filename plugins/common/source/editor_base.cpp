// SPDX-License-Identifier: MIT
#include "omt_ui/editor_base.h"

#include <cmath>
#include <locale>
#include <sstream>

#include "vstgui/lib/cframe.h"
#include "vstgui/lib/cvstguitimer.h"
#include "vstgui/lib/controls/cbuttons.h"
#include "platform.h"
#include "vstgui/lib/platform/iplatformfont.h"
#include "vstgui/lib/platform/iplatformframe.h"
#if SMTG_OS_LINUX
#include "linux_run_loop.h"
#include "vstgui/lib/platform/iplatformframecallback.h"
#endif

namespace omtui {

using Steinberg::Vst::ParamID;

namespace {

const CRect kCard(10, 10, kWidth - 10, 590);
constexpr double kHeaderBottom = 72;
const CRect kInner(22, 84, kWidth - 22, 578);
const CRect kStatusBox(kX0, 174, kX1, 250);
const CRect kNoticeBox(kX0, 258, kX1, 286);
const CRect kFooter(kX0, 594, kWidth - 22, kHeight - 6);

Steinberg::ViewRect scaledSize(double scale) {
    return {0, 0, static_cast<Steinberg::int32>(std::lround(kWidth * scale)), static_cast<Steinberg::int32>(std::lround(kHeight * scale))};
}

Steinberg::ViewRect* editorSize() {
    static Steinberg::ViewRect size = scaledSize(1);
    return &size;  // EditorView copies it
}

int listIndex(double normalized, int count) {
    return count <= 1 ? 0 : std::clamp(static_cast<int>(std::lround(normalized * (count - 1))), 0, count - 1);
}

}  // namespace

// ------------------------------------------------------------- background --
class BackgroundView : public CView {
public:
    BackgroundView(const CRect& r, const Theme* const* theme) : CView(r), theme_(theme) { setMouseEnabled(false); }

    void addField(const CRect& r) { fields_.push_back(r); }
    void setStatusKind(StatusKind k) { statusKind_ = k; invalidRect(kStatusBox); }
    void setNoticeKind(NoticeKind k) { noticeKind_ = k; invalidRect(kNoticeBox); }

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
        for (const CRect& f : fields_) fillRound(ctx, f, 6, t.field, t.fieldBorder);
        const bool good = statusKind_ == StatusKind::Good && !t.dark;
        fillRound(ctx, kStatusBox, 8, good ? t.goodFill : t.statusFill, good ? t.goodBorder : t.statusBorder);
        if (noticeKind_ == NoticeKind::Warning) fillRound(ctx, kNoticeBox, 6, t.warnFill, t.warnBorder);
        if (noticeKind_ == NoticeKind::Info) fillRound(ctx, kNoticeBox, 6, t.statusFill, t.statusBorder);
        if (!t.dark) {  // thin separator above the controls, as in the light design
            ctx->setFrameColor(t.innerBorder);
            ctx->drawLine(CPoint(kX0, 292), CPoint(kX1, 292));
        }
        setDirty(false);
    }

private:
    const Theme* const* theme_;
    std::vector<CRect> fields_;
    StatusKind statusKind_ = StatusKind::Neutral;
    NoticeKind noticeKind_ = NoticeKind::None;
};

// ----------------------------------------------------------------- numbers --
std::string ValueFormat::number(double normalized) const {
    if (minIsOff && normalized <= 1e-9) return "-inf";
    std::ostringstream s;
    s.imbue(std::locale::classic());
    s.setf(std::ios::fixed);
    s.precision(decimals);
    const double v = min + std::clamp(normalized, 0.0, 1.0) * (max - min);
    s << (std::fabs(v) < 0.5 * std::pow(10.0, -decimals) ? 0.0 : v);  // no "-0.0"
    return s.str();
}

bool ValueFormat::parse(const std::string& typed, double& normalized) const {
    std::string t;
    for (size_t i = 0; i < typed.size(); ++i) {
        if (typed.compare(i, 3, "\xE2\x88\x92") == 0) {  // typographic minus
            t += '-';
            i += 2;
        } else if (typed[i] != ' ' && typed[i] != '\t') {
            t += typed[i] == ',' ? '.' : typed[i];
        }
    }
    if (minIsOff && (t.rfind("-inf", 0) == 0 || t.rfind("-Inf", 0) == 0 || t.rfind("-\xE2\x88\x9E", 0) == 0)) {
        normalized = 0;
        return true;
    }
    // Sign, digits and one point; whatever follows must be the unit.
    size_t n = 0;
    while (n < t.size() && ((t[n] >= '0' && t[n] <= '9') || t[n] == '.' || ((t[n] == '-' || t[n] == '+') && n == 0))) ++n;
    std::string rest = t.substr(n), expected = unit;
    for (std::string* s : {&rest, &expected})
        for (char& c : *s) c = c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
    if (!rest.empty() && rest != expected) return false;
    std::istringstream in(t.substr(0, n));
    in.imbue(std::locale::classic());
    double v = 0;
    if (!(in >> v) || !in.eof()) return false;
    normalized = std::clamp((v - min) / (max - min), 0.0, 1.0);
    return true;
}

// ---------------------------------------------------------- window and views --
EditorBase::EditorBase(Steinberg::Vst::EditController* controller) : VSTGUIEditor(controller, editorSize()) {}

bool PLUGIN_API EditorBase::open(void* parent, const PlatformType& platformType) {
    if (frame) return false;
    fitScale(parent);  // its monitor may not be the one supposed before; attached() tells the DAW the size
    if (!createFrame()) return false;
#if SMTG_OS_LINUX
    const auto config = linuxFrameConfig(plugFrame);
    const bool opened = frame->open(parent, platformType, config.get());
#else
    const bool opened = frame->open(parent, platformType);
#endif
    if (!opened) {
        frame->forget();
        frame = nullptr;
        removeViews();
        return false;
    }
    updateNow();
    timer_ = makeOwned<CVSTGUITimer>([this](CVSTGUITimer*) { updateNow(); }, 50);
    return true;
}

bool EditorBase::createFrame() {
    if (!getController() || frame) return false;
    reloadLanguagePreference();  // another program may have changed it
    frame = new CFrame(CRect(0, 0, kWidth, kHeight), this);
    frame->enableTooltips(true);  // off by default in VSTGUI
    build();
    applyScale();
    return true;
}

// ----------------------------------------------------------- display scale --
void EditorBase::applyScale() {
    const Steinberg::ViewRect size = scaledSize(scale_);
    frame->setZoom(scale_);
    frame->setSize(size.getWidth(), size.getHeight());  // whole pixels
}

ScreenArea EditorBase::screenArea(void* window) const { return platform::screenArea(window); }

void* EditorBase::nativeWindow() const {
    return frame && frame->getPlatformFrame() ? frame->getPlatformFrame()->getPlatformRepresentation() : nullptr;
}

/// Decides the scale for the monitor of `window` and, if it changes, the size.
void EditorBase::fitScale(void* window) {
    screen_ = screenArea(window);
    const double scale = fittingScale(hostScale_, kWidth, kHeight, screen_.width, screen_.height);
    if (std::fabs(scale - scale_) < 1e-4) return;
    scale_ = scale;
    Steinberg::ViewRect size = scaledSize(scale_);
    setRect(size);  // what getSize() answers, also before the window opens
    if (!frame) return;
    frame->setFocusView(nullptr);  // the native text field does not follow the zoom
    applyScale();
    if (plugFrame) plugFrame->resizeView(this, &size);
}

/// The user took the window to another monitor, or the work area changed.
void EditorBase::followMonitor() {
    if (hostScale_ <= 1 || inGesture() || isTyping()) return;
    const ScreenArea now = screenArea(nativeWindow());
    if (now.moving) return;  // when it is dropped
    // A window between two monitors can change to the other one just because of
    // its new size. It is decided again only if it moves, or it would never stop.
    const bool moved = now.windowX != screen_.windowX || now.windowY != screen_.windowY;
    const bool areaChanged = now.monitor == screen_.monitor && (now.width != screen_.width || now.height != screen_.height);
    if (moved || areaChanged) fitScale(nativeWindow());
}

Steinberg::tresult PLUGIN_API EditorBase::setContentScaleFactor(ScaleFactor factor) {
    if (!(factor >= 0.5f && factor <= 8.0f)) return Steinberg::kInvalidArgument;  // NaN too
    hostScale_ = factor;
    fitScale(nativeWindow());
    return Steinberg::kResultTrue;
}

Steinberg::tresult PLUGIN_API EditorBase::queryInterface(const Steinberg::TUID iid, void** obj) {
#if !SMTG_OS_MACOS  // macOS scales the windows itself
    QUERY_INTERFACE(iid, obj, Steinberg::IPlugViewContentScaleSupport::iid, Steinberg::IPlugViewContentScaleSupport)
#endif
    return VSTGUIEditor::queryInterface(iid, obj);
}

// ------------------------------------------------------------------ typing --
void EditorBase::onTextEditPlatformControlTookFocus(CTextEdit*) {
    if (frame && frame->getPlatformFrame()) platform::typingStarted(frame->getPlatformFrame()->getPlatformRepresentation());
}

void EditorBase::onTextEditPlatformControlLostFocus(CTextEdit*) {
    if (frame && frame->getPlatformFrame()) platform::typingEnded(frame->getPlatformFrame()->getPlatformRepresentation());
}

void PLUGIN_API EditorBase::close() {
    timer_ = nullptr;
    if (!frame) return;
    frame->setFocusView(nullptr);  // commits a text being typed, while everything exists
    closing_ = true;
    frame->close();
    frame = nullptr;
    removeViews();
    closing_ = false;
}

/// Forgets the views (the frame deletes them).
void EditorBase::removeViews() {
    if (getController())
        for (int id : editing_) getController()->endEdit(static_cast<ParamID>(id));
    editing_.clear();
    gestures_ = 0;
    background_ = nullptr;
    themeButton_ = nullptr;
    languageMenu_ = nullptr;
    status_[0] = status_[1] = status_[2] = notice_ = nullptr;
    labels_.clear();
    menus_.clear();
    textFields_.clear();
    buttons_.clear();
    checks_.clear();
    paramControls_.clear();
    values_.clear();
    contentRemoved();
}

void EditorBase::build() {
    language_ = languageGeneration();
    activeTheme_ = &theme();
    statusKind_ = StatusKind::Neutral;
    noticeKind_ = NoticeKind::None;
    for (std::string& t : statusTooltip_) t.clear();
    background_ = new BackgroundView(CRect(0, 0, kWidth, kHeight), &activeTheme_);
    frame->addView(background_);

    // ---- header
    frame->addView(new LogoView(CRect(28, 22, 28 + LogoView::kLogoWidth, 22 + LogoView::kLogoHeight), omtLogo()));
    addLabel(CRect(68, 17, 590, 44), title(), Role::Title);
    addLabel(CRect(68, 44, 590, 62), subtitle(), Role::Dim);
    std::vector<std::string> names{tr(Str::language_auto)};
    for (const Language& l : languages()) names.emplace_back(l.nativeName);
    languageMenu_ = addMenu(CRect(596, 27, 694, 55), kTagLanguage, names);
    languageMenu_->setTooltipText(tr(Str::language_tooltip));
    themeButton_ = new ThemeButton(CRect(702, 27, 732, 55), this, kTagTheme, &activeTheme_);
    themeButton_->setTooltipText(tr(Str::theme_tooltip));
    frame->addView(themeButton_);

    // ---- status and notice
    status_[0] = addLabel(CRect(kX0 + 14, 180, kX1 - 14, 203), "", Role::Status);
    status_[0]->setFont(fontLabel());
    status_[1] = addLabel(CRect(kX0 + 14, 204, kX1 - 14, 224), "", Role::Text);
    status_[2] = addLabel(CRect(kX0 + 14, 225, kX1 - 14, 245), "", Role::Dim);
    notice_ = addLabel(CRect(kNoticeBox.left + 12, kNoticeBox.top, kNoticeBox.right - 12, kNoticeBox.bottom), "", Role::Notice);
    notice_->setFont(fontField());

    buildContent();

    // ---- footer: the author's mark, away from the OMT logo
    frame->addView(new AuthorMarkView(kFooter, authorBadge(), &activeTheme_));
    applyTheme();
}

CTextLabel* EditorBase::addLabel(const CRect& r, const char* text, Role role) {
    auto* l = new CTextLabel(r);
    l->setFont(role == Role::Label ? fontLabel() : role == Role::Title ? fontTitle() : fontSmall());
    l->setHoriAlign(kLeftText);
    l->setTransparency(true);
    l->setStyle(CParamDisplay::kNoFrame);
    l->setMouseEnabled(false);
    l->setTextTruncateMode(CTextLabel::kTruncateTail);
    l->setText(text);
    frame->addView(l);
    labels_.emplace_back(l, role);
    return l;
}

ThemedMenu* EditorBase::addMenu(const CRect& r, int tag, const std::vector<std::string>& items) {
    auto* m = new ThemedMenu(r, this, tag, &activeTheme_);
    for (const auto& s : items) m->addEntry(s.c_str());
    m->setFont(fontField());
    frame->addView(m);
    menus_.push_back(m);
    return m;
}

ThemedMenu* EditorBase::addParamMenu(const CRect& r, ParamID id, const std::vector<std::string>& items) {
    auto* m = addMenu(r, static_cast<int>(id), items);
    paramControls_[static_cast<int>(id)] = m;
    return m;
}

ThemedSlider* EditorBase::addParamSlider(const CRect& slider, const CRect& number, ParamID id, const ValueFormat& format) {
    auto* s = new ThemedSlider(slider, this, static_cast<int32_t>(id), &activeTheme_);
    s->setDefaultValue(static_cast<float>(defaultNormalized(id)));
    s->setTooltipText(tr(Str::slider_tooltip));
    frame->addView(s);
    paramControls_[static_cast<int>(id)] = s;
    auto* v = new ValueEdit(number, this, kTagValueEdit + static_cast<int>(id));
    v->setTooltipText(tr(Str::value_tooltip));
    v->registerTextEditListener(this);
    frame->addView(v);
    values_[static_cast<int>(id)] = {v, format};
    return s;
}

CCheckBox* EditorBase::addParamCheck(const CRect& r, ParamID id, Str text) {
    auto* c = new CCheckBox(r, this, static_cast<int32_t>(id), tr(text));
    c->setFont(fontField());
    frame->addView(c);
    checks_.push_back(c);
    paramControls_[static_cast<int>(id)] = c;
    return c;
}

CTextEdit* EditorBase::addTextField(const CRect& r, int tag) {
    background_->addField(r);
    CRect inner = r;
    inner.inset(3, 3);
    auto* e = new TextField(inner, this, tag, "");
    e->setStyle(CParamDisplay::kNoFrame);
    e->setFont(fontField());
    e->setHoriAlign(kLeftText);
    e->setTextInset(CPoint(7, 0));
    e->registerTextEditListener(this);
    frame->addView(e);
    textFields_.push_back(e);
    return e;
}

CTextButton* EditorBase::addButton(const CRect& r, int tag, Str text) {
    auto* b = new CTextButton(r, this, tag, tr(text));
    b->setFont(fontField());
    b->setRoundRadius(6);
    frame->addView(b);
    buttons_.push_back(b);
    return b;
}

void EditorBase::applyTheme() {
    if (!frame) return;
    activeTheme_ = &theme();
    const Theme& t = *activeTheme_;
    const CColor clear(0, 0, 0, 0);
    for (auto& [l, role] : labels_) {
        switch (role) {
            case Role::Label: l->setFontColor(t.label); break;
            case Role::Text: l->setFontColor(t.text); break;
            case Role::Dim: l->setFontColor(t.dim); break;
            case Role::Title: l->setFontColor(t.title); break;
            case Role::Notice: l->setFontColor(noticeKind_ == NoticeKind::Info ? t.text : t.warnText); break;
            case Role::Status:
                l->setFontColor(statusKind_ == StatusKind::Good      ? t.goodText
                                : statusKind_ == StatusKind::Pending ? t.pendingText
                                : statusKind_ == StatusKind::Bad     ? t.badText
                                                                     : t.dim);
                break;
        }
    }
    for (ThemedMenu* m : menus_) m->setFontColor(t.fieldText);
    for (CTextEdit* e : textFields_) {
        e->setFontColor(t.fieldText);
        e->setBackColor(t.field);
        e->setFrameColor(clear);
    }
    for (auto& [id, v] : values_) {
        v.view->setFontColor(t.text);
        v.view->setBackColor(t.field);  // only while typing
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
    for (CCheckBox* c : checks_) {
        c->setFontColor(t.label);
        c->setBoxFillColor(t.field);
        c->setBoxFrameColor(t.fieldBorder);
        c->setCheckMarkColor(t.dark ? t.accentB : t.accentA);
    }
    if (themeButton_) themeButton_->setValue(t.dark ? 0.f : 1.f);
    frame->invalid();
}

// --------------------------------------------------------------- controls ---
void EditorBase::controlBeginEdit(CControl* control) {
    ++gestures_;
    const int tag = control->getTag();
    if (paramControls_.count(tag) && editing_.insert(tag).second) getController()->beginEdit(static_cast<ParamID>(tag));
}

void EditorBase::controlEndEdit(CControl* control) {
    gestures_ = std::max(0, gestures_ - 1);
    const int tag = control->getTag();
    if (editing_.erase(tag)) getController()->endEdit(static_cast<ParamID>(tag));
}

void EditorBase::valueChanged(CControl* control) {
    if (closing_ || !frame || !control || !getController()) return;
    const int tag = control->getTag();
    if (tag == kTagTheme) {
        selectTheme(control->getValue() > 0.5f ? 1 : 0);
        applyTheme();
        return;
    }
    if (tag == kTagLanguage) {
        // The editors rebuild their views on their next update (never here,
        // inside a callback of one of those views).
        const int i = static_cast<int>(languageMenu_->getCurrentIndex());
        if (i <= 0) setLanguagePreference("auto");
        else if (i <= static_cast<int>(languages().size())) setLanguagePreference(languages()[static_cast<size_t>(i - 1)].code);
        return;
    }
    if (tag >= kTagValueEdit) {
        const auto it = values_.find(tag - kTagValueEdit);
        double norm = 0;
        if (it != values_.end() && it->second.format.parse(it->second.view->getText().getString(), norm))
            editParameter(static_cast<ParamID>(it->first), norm, true);
        return;
    }
    if (!paramControls_.count(tag)) {
        onControl(tag, control);
        return;
    }
    double norm = control->getValueNormalized();
    if (auto* menu = dynamic_cast<COptionMenu*>(control)) {
        const int n = static_cast<int>(menu->getNbEntries());
        norm = n <= 1 ? 0.0 : static_cast<double>(menu->getCurrentIndex()) / (n - 1);
    } else if (values_.count(tag) && std::fabs(control->getValue() - control->getDefaultValue()) < 1e-7f) {
        norm = defaultNormalized(static_cast<ParamID>(tag));  // exactly 0 dB, not the nearest float
    }
    editParameter(static_cast<ParamID>(tag), norm, editing_.count(tag) == 0);
}

void EditorBase::syncParamControls() {
    for (auto& [id, control] : paramControls_) {
        if (editing_.count(id)) continue;
        const double norm = getController()->getParamNormalized(static_cast<ParamID>(id));
        if (auto* menu = dynamic_cast<COptionMenu*>(control)) {
            const int idx = listIndex(norm, static_cast<int>(menu->getNbEntries()));
            if (menu->getCurrentIndex() != idx) {
                menu->setCurrent(idx);
                menu->invalid();
            }
        } else if (std::fabs(control->getValueNormalized() - norm) > 1e-6) {
            control->setValueNormalized(static_cast<float>(norm));
            control->invalid();
        }
    }
    for (auto& [id, v] : values_) {
        const double norm = getController()->getParamNormalized(static_cast<ParamID>(id));
        v.view->setValueText(v.format.text(norm), v.format.number(norm));
    }
    const std::string preference = languagePreference();
    int index = 0;
    for (size_t i = 0; i < languages().size(); ++i)
        if (preference == languages()[i].code) index = static_cast<int>(i) + 1;
    if (!inGesture() && languageMenu_->getCurrentIndex() != index) {
        languageMenu_->setCurrent(index);
        languageMenu_->invalid();
    }
}

// ----------------------------------------------------------------- update ---
void EditorBase::updateNow() {
    if (!frame || !getController()) return;
    // A change of language waits while a menu is open or a text is being typed
    // (rebuilding would confirm it half-written).
    if (language_ != languageGeneration() && !inGesture() && !isTyping()) {
        frame->setFocusView(nullptr);
        closing_ = true;
        removeViews();
        frame->removeAll();
        closing_ = false;
        build();
    }
    if (activeTheme_ != &theme()) applyTheme();  // restored from the project
    followMonitor();
    syncParamControls();
    updateContent();
}

bool EditorBase::isTyping() const {
    const CView* focus = frame ? frame->getFocusView() : nullptr;
    if (!focus) return false;
    for (const CTextEdit* e : textFields_)
        if (e == focus) return true;
    for (const auto& [id, v] : values_)
        if (v.view == focus) return true;
    return false;
}

void EditorBase::setStatus(StatusKind kind, const std::string& line1, const std::string& line2, const std::string& line3) {
    if (kind != statusKind_) {
        statusKind_ = kind;
        background_->setStatusKind(kind);
        applyTheme();
    }
    status_[0]->setText(line1.c_str());
    status_[1]->setText(line2.c_str());
    status_[2]->setText(line3.c_str());
}

void EditorBase::setNotice(NoticeKind kind, const std::string& text) {
    if (kind != noticeKind_) {
        noticeKind_ = kind;
        background_->setNoticeKind(kind);
        applyTheme();
    }
    notice_->setText(text.c_str());
}

void EditorBase::setStatusTooltip(int line, const char* text) {
    const auto i = static_cast<size_t>(line);
    std::string t = text ? text : "";
    if (t == statusTooltip_[i]) return;
    statusTooltip_[i] = t;
    // VSTGUI breaks tooltips at a backslash followed by "n", not at a newline.
    for (size_t p = 0; (p = t.find('\n', p)) != std::string::npos; p += 2) t.replace(p, 1, "\\n");
    status_[i]->setTooltipText(t.empty() ? nullptr : t.c_str());
    status_[i]->setMouseEnabled(!t.empty());  // tooltips only work on views that see the mouse
}

void EditorBase::setEnabled(CView* view, bool enabled) {
    view->setMouseEnabled(enabled);
    view->setAlphaValue(enabled ? 1.0f : 0.35f);
}

std::vector<std::string> EditorBase::textsThatDoNotFit() {
    std::vector<std::string> out;
    auto check = [&](const UTF8String& text, CFontRef f, double available) {
        if (text.empty() || !f || !f->getPlatformFont() || !f->getPlatformFont()->getPainter()) return;
        const double needed = f->getPlatformFont()->getPainter()->getStringWidth(nullptr, text.getPlatformString(), true);
        if (needed > available)
            out.push_back(text.getString() + " (" + std::to_string(std::lround(needed)) + " > " + std::to_string(std::lround(available)) + ")");
    };
    for (auto& [l, role] : labels_) check(l->getText(), l->getFont(), l->getWidth());
    for (ThemedMenu* m : menus_)
        for (int32_t i = 0; i < m->getNbEntries(); ++i) check(m->getEntry(i)->getTitle(), m->getFont(), m->textWidth());
    for (CTextButton* b : buttons_) check(b->getTitle(), b->getFont(), b->getWidth() - 8);
    for (CCheckBox* c : checks_) check(c->getTitle(), c->getFont(), c->getWidth() - 24);
    for (CTextEdit* e : textFields_) check(e->getPlaceholderString(), e->getFont(), e->getWidth() - 14);
    return out;
}

}  // namespace omtui
