// SPDX-License-Identifier: MIT
// OMT Send - editor. Window, header, footer, themes, languages and controls
// come from plugins/common (omt_ui_common).
#pragma once

#include "omt_ui/editor_base.h"

namespace omtsend {

class SendController;

class SendEditor : public omtui::EditorBase {
public:
    explicit SendEditor(SendController* controller);

protected:
    const char* title() const override;
    omtui::Str subtitle() const override;
    void buildContent() override;
    void updateContent() override;
    void contentRemoved() override;
    void onControl(int tag, VSTGUI::CControl* control) override;
    int themeIndex() const override;
    void selectTheme(int index) override;
    void editParameter(Steinberg::Vst::ParamID id, double normalized, bool gesture) override;
    double defaultNormalized(Steinberg::Vst::ParamID id) const override;

private:
    void updateName();
    void updateStatusAndNotice();
    void updateChannels();
    SendController* ctrl() const;

    VSTGUI::CTextEdit* nameEdit_ = nullptr;
    VSTGUI::CTextButton* autoName_ = nullptr;
    VSTGUI::CTextButton* nextFree_ = nullptr;
    VSTGUI::CTextLabel* mapping_ = nullptr;
    omtui::ChannelMapView* map_ = nullptr;
    omtui::MeterView* meters_ = nullptr;
};

}  // namespace omtsend
