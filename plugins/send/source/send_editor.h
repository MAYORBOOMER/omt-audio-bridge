// SPDX-License-Identifier: MIT
// OMT Send - editor built in code with VSTGUI (no .uidesc, no bitmaps), with
// the dark and light themes of OMT Receive.
#pragma once

#include <map>
#include <set>
#include <string>
#include <utility>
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

namespace omtsend {

class SendController;
class MeterView;
class BackgroundView;
class ThemeButton;
class ChannelMapView;

class SendEditor : public Steinberg::Vst::VSTGUIEditor, public VSTGUI::IControlListener {
public:
    explicit SendEditor(SendController* controller);

    bool PLUGIN_API open(void* parent, const VSTGUI::PlatformType& platformType) override;
    void PLUGIN_API close() override;

    void valueChanged(VSTGUI::CControl* control) override;
    void controlBeginEdit(VSTGUI::CControl* control) override;
    void controlEndEdit(VSTGUI::CControl* control) override;

    /// Builds the view tree without a host window (open() calls it; also used
    /// by tests/send_snapshot.cpp to render the editor offscreen).
    bool createFrame();
    /// Refreshes controls, status text, channel map and meters once.
    void updateNow();

private:
    void applyTheme();
    void syncControls();
    void updateStatus();
    VSTGUI::CTextLabel* addLabel(const VSTGUI::CRect& r, const char* text, int role);
    VSTGUI::COptionMenu* addMenu(const VSTGUI::CRect& r, int tag, const std::vector<std::string>& items);
    VSTGUI::CTextButton* addButton(const VSTGUI::CRect& r, int tag, const char* text);
    SendController* ctrl() const;
    const omtreceive::Theme& theme() const;

    VSTGUI::SharedPointer<VSTGUI::CVSTGUITimer> timer_;
    const omtreceive::Theme* activeTheme_ = nullptr;  // views point at this member
    BackgroundView* background_ = nullptr;
    ThemeButton* themeButton_ = nullptr;
    VSTGUI::CTextEdit* nameEdit_ = nullptr;
    VSTGUI::CTextButton* autoName_ = nullptr;
    VSTGUI::CTextButton* nextFree_ = nullptr;
    VSTGUI::CCheckBox* mute_ = nullptr;
    VSTGUI::CTextLabel* status1_ = nullptr;
    VSTGUI::CTextLabel* status2_ = nullptr;
    VSTGUI::CTextLabel* status3_ = nullptr;
    VSTGUI::CTextLabel* warning_ = nullptr;
    VSTGUI::CTextLabel* gainValue_ = nullptr;
    VSTGUI::CTextLabel* mapping_ = nullptr;
    ChannelMapView* map_ = nullptr;
    MeterView* meters_ = nullptr;

    std::vector<std::pair<VSTGUI::CTextLabel*, int>> labels_;  // label, role
    std::vector<VSTGUI::CControl*> fields_;                    // menus and text edit
    std::vector<VSTGUI::CTextButton*> buttons_;
    std::map<int, VSTGUI::CControl*> paramControls_;           // param id -> control
    std::set<int> editing_;                                    // param ids in a user gesture
    int statusKind_ = -1;
};

}  // namespace omtsend
