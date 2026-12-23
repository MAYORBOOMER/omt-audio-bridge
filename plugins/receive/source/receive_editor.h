// SPDX-License-Identifier: MIT
// OMT Receive - editor built in code with VSTGUI (no .uidesc, no bitmaps).
// Two colour themes (dark / light) following the designs in
// "INTERFAZ VISUAL"; the sun/moon button in the header switches them.
#pragma once

#include <map>
#include <set>
#include <string>
#include <vector>

#include "public.sdk/source/vst/vstguieditor.h"
#include "receive_theme.h"
#include "vstgui/lib/controls/icontrollistener.h"

namespace VSTGUI {
class COptionMenu;
class CTextLabel;
class CTextEdit;
class CTextButton;
class CCheckBox;
class CControl;
class CVSTGUITimer;
}  // namespace VSTGUI

namespace omtreceive {

class ReceiveController;
class MeterView;
class BackgroundView;
class ThemeButton;
class LogoView;

class ReceiveEditor : public Steinberg::Vst::VSTGUIEditor, public VSTGUI::IControlListener {
public:
    explicit ReceiveEditor(ReceiveController* controller);

    bool PLUGIN_API open(void* parent, const VSTGUI::PlatformType& platformType) override;
    void PLUGIN_API close() override;

    void valueChanged(VSTGUI::CControl* control) override;
    void controlBeginEdit(VSTGUI::CControl* control) override;
    void controlEndEdit(VSTGUI::CControl* control) override;

    /// Builds the view tree without a host window (open() calls it; also used
    /// by tests/receive_snapshot.cpp to render the editor offscreen).
    bool createFrame();
    /// Refreshes source list, controls, status text and meters once.
    void updateNow();
    /// Applies the controller's theme to every view.
    void applyTheme();

private:
    void onTimer();
    void refreshSources(bool force);
    void syncParamControls();
    void updateStatusText();
    VSTGUI::CTextLabel* addLabel(const VSTGUI::CRect& r, const char* text, int role);
    VSTGUI::COptionMenu* addMenu(const VSTGUI::CRect& r, int tag, const std::vector<std::string>& items);
    ReceiveController* ctrl() const;
    const Theme& theme() const;

    VSTGUI::SharedPointer<VSTGUI::CVSTGUITimer> timer_;
    const Theme* activeTheme_ = nullptr;  // views point at this member
    BackgroundView* background_ = nullptr;
    LogoView* logo_ = nullptr;
    ThemeButton* themeButton_ = nullptr;
    VSTGUI::COptionMenu* sourceMenu_ = nullptr;
    VSTGUI::CTextEdit* addressEdit_ = nullptr;
    VSTGUI::CTextButton* refresh_ = nullptr;
    VSTGUI::CCheckBox* mute_ = nullptr;
    VSTGUI::CTextLabel* title_ = nullptr;
    VSTGUI::CTextLabel* status1_ = nullptr;
    VSTGUI::CTextLabel* status2_ = nullptr;
    VSTGUI::CTextLabel* status3_ = nullptr;
    VSTGUI::CTextLabel* warning_ = nullptr;
    VSTGUI::CTextLabel* gainValue_ = nullptr;
    VSTGUI::CTextLabel* latencyValue_ = nullptr;
    VSTGUI::CTextLabel* mapping_ = nullptr;
    MeterView* meters_ = nullptr;

    std::vector<std::pair<VSTGUI::CTextLabel*, int>> labels_;  // label, role (see kRole*)
    std::vector<VSTGUI::CControl*> fields_;                    // menus and text edit (themed text)
    std::map<int, VSTGUI::CControl*> paramControls_;           // param id -> control
    std::set<int> editing_;                                    // param ids in a user gesture
    std::vector<std::string> menuSources_;                     // entries after "(none)"
    int statusKind_ = -1;
    int tick_ = 0;
};

}  // namespace omtreceive
