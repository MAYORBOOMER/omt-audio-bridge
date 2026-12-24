// SPDX-License-Identifier: MIT
// OMT Audio Bridge - what the editors of the three plugins have in common:
// window, header (OMT logo, title, language and theme), status box, notice
// line, controls bound to parameters, footer (author's mark), themes and
// language. A plugin's editor adds its controls in buildContent() and refreshes
// them in updateContent().
#pragma once

#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "omt_ui/screen_scale.h"
#include "omt_ui/strings.h"
#include "omt_ui/theme.h"
#include "omt_ui/widgets.h"
#include "pluginterfaces/gui/iplugviewcontentscalesupport.h"
#include "public.sdk/source/vst/vsteditcontroller.h"
#include "public.sdk/source/vst/vstguieditor.h"
#include "vstgui/lib/controls/icontrollistener.h"
#include "vstgui/lib/controls/itexteditlistener.h"

namespace VSTGUI {
class CTextButton;
class CCheckBox;
class CVSTGUITimer;
}  // namespace VSTGUI

namespace omtui {

class BackgroundView;

// ----- grid of the window (see the designs in "INTERFAZ VISUAL")
constexpr int kWidth = 760;
constexpr int kHeight = 688;
constexpr double kX0 = 40, kFieldX = 130, kX1 = kWidth - 40;

enum class Role { Label, Text, Dim, Title, Status, Notice };
enum class StatusKind { Neutral, Good, Pending, Bad };
/// Info: useful to know. Warning: something needs the user's attention.
enum class NoticeKind { None, Info, Warning };

/// How a linear parameter is shown and typed.
struct ValueFormat {
    double min = 0, max = 1;
    int decimals = 1;
    const char* unit = "";
    bool minIsOff = false;  // the minimum is shown as "-inf"

    std::string number(double normalized) const;
    std::string text(double normalized) const { return number(normalized) + " " + unit; }
    /// Accepts "-6", "-6,5", "-6.5 dB", "-inf"; limits to the range. False if it is not a number.
    bool parse(const std::string& typed, double& normalized) const;
};

class EditorBase : public Steinberg::Vst::VSTGUIEditor,
                   public Steinberg::IPlugViewContentScaleSupport,
                   public VSTGUI::IControlListener,
                   private VSTGUI::ITextEditListener {
public:
    explicit EditorBase(Steinberg::Vst::EditController* controller);

    bool PLUGIN_API open(void* parent, const VSTGUI::PlatformType& platformType) final;
    void PLUGIN_API close() final;
    void valueChanged(VSTGUI::CControl* control) final;
    void controlBeginEdit(VSTGUI::CControl* control) final;
    void controlEndEdit(VSTGUI::CControl* control) final;

    /// Windows display scale (1.25 = 125 %), given by the DAW: the window grows
    /// with it, as far as it fits in the monitor (fittingScale()). The layout
    /// does not change; only the frame's zoom does.
    Steinberg::tresult PLUGIN_API setContentScaleFactor(ScaleFactor factor) final;
    Steinberg::tresult PLUGIN_API queryInterface(const Steinberg::TUID iid, void** obj) final;
    DELEGATE_REFCOUNT(Steinberg::Vst::VSTGUIEditor)

    /// Builds the views without a host window (open() calls it; the snapshot
    /// tools use it to draw offscreen).
    bool createFrame();
    /// One refresh: language, theme, controls and content. Runs every 50 ms.
    void updateNow();
    /// Texts wider than their place, for tests ("text (needed > available)").
    std::vector<std::string> textsThatDoNotFit();

protected:
    // ----- what each plugin defines
    virtual const char* title() const = 0;
    virtual Str subtitle() const = 0;
    virtual void buildContent() = 0;
    virtual void updateContent() = 0;
    /// The views are gone (window closed or language changed): forget the pointers.
    virtual void contentRemoved() = 0;
    /// A control that is not bound to a parameter. Use tags >= kFirstFreeTag.
    virtual void onControl(int tag, VSTGUI::CControl* control) = 0;
    virtual int themeIndex() const = 0;
    virtual void selectTheme(int index) = 0;
    virtual void editParameter(Steinberg::Vst::ParamID id, double normalized, bool gesture) = 0;
    virtual double defaultNormalized(Steinberg::Vst::ParamID id) const = 0;

    /// The monitor of the plugin's window (nullptr: not open yet). Tests replace it.
    virtual ScreenArea screenArea(void* window) const;

    // ----- building blocks for buildContent()
    static constexpr int kFirstFreeTag = 1000;
    VSTGUI::CTextLabel* addLabel(const VSTGUI::CRect& r, const char* text, Role role);
    VSTGUI::CTextLabel* addLabel(const VSTGUI::CRect& r, Str text, Role role) { return addLabel(r, tr(text), role); }
    ThemedMenu* addMenu(const VSTGUI::CRect& r, int tag, const std::vector<std::string>& items);
    ThemedMenu* addParamMenu(const VSTGUI::CRect& r, Steinberg::Vst::ParamID id, const std::vector<std::string>& items);
    /// Slider plus its number. Double click on the number: type it. Double
    /// click or Alt+click on the slider: default value.
    ThemedSlider* addParamSlider(const VSTGUI::CRect& slider, const VSTGUI::CRect& number, Steinberg::Vst::ParamID id,
                                 const ValueFormat& format);
    VSTGUI::CCheckBox* addParamCheck(const VSTGUI::CRect& r, Steinberg::Vst::ParamID id, Str text);
    VSTGUI::CTextEdit* addTextField(const VSTGUI::CRect& r, int tag);
    VSTGUI::CTextButton* addButton(const VSTGUI::CRect& r, int tag, Str text);
    void addView(VSTGUI::CView* view) { frame->addView(view); }
    const Theme* const* themePointer() const { return &activeTheme_; }

    // ----- for updateContent()
    void setStatus(StatusKind kind, const std::string& line1, const std::string& line2, const std::string& line3);
    void setNotice(NoticeKind kind, const std::string& text);
    /// Explains a line of the status box (0..2) when the mouse stops on it.
    /// nullptr: no explanation.
    void setStatusTooltip(int line, const char* text);
    VSTGUI::CControl* paramControl(Steinberg::Vst::ParamID id) const { return paramControls_.at(static_cast<int>(id)); }
    static void setEnabled(VSTGUI::CView* view, bool enabled);
    /// The user is dragging a control or has a menu open.
    bool inGesture() const { return gestures_ > 0; }
    /// A text field or a number has the keyboard.
    bool isTyping() const;

private:
    static constexpr int kTagTheme = 900, kTagLanguage = 901, kTagValueEdit = 100000;  // + parameter id
    void build();
    void applyScale();
    void fitScale(void* window);
    void followMonitor();
    void* nativeWindow() const;
    // A text field got / lost the keyboard (native control created / destroyed).
    void onTextEditPlatformControlTookFocus(VSTGUI::CTextEdit*) final;
    void onTextEditPlatformControlLostFocus(VSTGUI::CTextEdit*) final;
    void removeViews();
    void applyTheme();
    void syncParamControls();
    const Theme& theme() const { return themeFor(themeIndex()); }

    VSTGUI::SharedPointer<VSTGUI::CVSTGUITimer> timer_;
    const Theme* activeTheme_ = nullptr;  // the views point at this member
    unsigned language_ = 0;               // languageGeneration() the views were built with
    int gestures_ = 0;
    double hostScale_ = 1.0;  // given by the DAW
    double scale_ = 1.0;      // in use: hostScale_, or less if the window would not fit
    ScreenArea screen_;       // where scale_ was decided
    std::string statusTooltip_[3];
    bool closing_ = false;
    StatusKind statusKind_ = StatusKind::Neutral;
    NoticeKind noticeKind_ = NoticeKind::None;

    struct Value {
        ValueEdit* view;
        ValueFormat format;
    };
    BackgroundView* background_ = nullptr;
    ThemeButton* themeButton_ = nullptr;
    ThemedMenu* languageMenu_ = nullptr;
    VSTGUI::CTextLabel *status_[3] = {}, *notice_ = nullptr;
    std::vector<std::pair<VSTGUI::CTextLabel*, Role>> labels_;
    std::vector<ThemedMenu*> menus_;
    std::vector<VSTGUI::CTextEdit*> textFields_;
    std::vector<VSTGUI::CTextButton*> buttons_;
    std::vector<VSTGUI::CCheckBox*> checks_;
    std::map<int, VSTGUI::CControl*> paramControls_;  // parameter id -> control
    std::map<int, Value> values_;                     // parameter id -> number
    std::set<int> editing_;                           // parameters in a user gesture
};

}  // namespace omtui
