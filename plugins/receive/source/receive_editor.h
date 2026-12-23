// SPDX-License-Identifier: MIT
// OMT Receive - editor (insert and Multi variants). Window, header, footer,
// themes, languages and controls come from plugins/common (omt_ui_common).
#pragma once

#include <string>
#include <vector>

#include "omt_ui/editor_base.h"

namespace omtreceive {

class ReceiveController;

class ReceiveEditor : public omtui::EditorBase {
public:
    explicit ReceiveEditor(ReceiveController* controller);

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
    void refreshSources(bool force);
    void updateMapping();
    void updateStatusAndNotice();
    void updateMeters();
    ReceiveController* ctrl() const;

    omtui::ThemedMenu* sourceMenu_ = nullptr;
    VSTGUI::CTextEdit* addressEdit_ = nullptr;
    VSTGUI::CTextLabel* latencyInfo_ = nullptr;
    VSTGUI::CTextLabel* mapping_ = nullptr;
    omtui::MeterView* meters_ = nullptr;
    std::vector<std::string> menuSources_;  // entries after "(none)"
    int tick_ = 0;
};

}  // namespace omtreceive
