// SPDX-License-Identifier: MIT
#include "send_editor.h"

#include "send_controller.h"
#include "send_ids.h"
#include "send_state.h"
#include "vstgui/lib/cframe.h"
#include "vstgui/lib/controls/cbuttons.h"

namespace omtsend {

using namespace VSTGUI;
using omtui::NoticeKind;
using omtui::Role;
using omtui::StatusKind;
using omtui::Str;
using omtui::fmt;
using omtui::kFieldX;
using omtui::kX0;
using omtui::kX1;
using omtui::tr;
using Steinberg::Vst::ParamID;

namespace {

enum { kTagName = 1000, kTagAutoName, kTagNextFree, kTagMap };

const char* kDot = "  \xE2\x80\xA2  ";  // bullet

/// "3" or "3-4" for 0-based first.
std::string range(int first, int count) {
    return count <= 1 ? std::to_string(first + 1) : std::to_string(first + 1) + "-" + std::to_string(first + count);
}

}  // namespace

SendEditor::SendEditor(SendController* controller) : EditorBase(controller) {}

SendController* SendEditor::ctrl() const { return static_cast<SendController*>(getController()); }
const char* SendEditor::title() const { return kName; }
Str SendEditor::subtitle() const { return Str::tx_subtitle; }
int SendEditor::themeIndex() const { return ctrl() ? ctrl()->theme() : 0; }
void SendEditor::selectTheme(int index) { ctrl()->setTheme(index); }
void SendEditor::editParameter(ParamID id, double normalized, bool gesture) { ctrl()->editParameter(id, normalized, gesture); }
double SendEditor::defaultNormalized(ParamID id) const { return defaultNorm(id); }

// ------------------------------------------------------------------ views ---
void SendEditor::buildContent() {
    // ---- source name and mode
    addLabel(CRect(kX0, 96, kFieldX - 4, 124), Str::tx_name, Role::Label);
    nameEdit_ = addTextField(CRect(kFieldX, 96, 570, 124), kTagName);
    autoName_ = addButton(CRect(582, 96, kX1, 124), kTagAutoName, Str::tx_auto_name);
    autoName_->setTooltipText(tr(Str::tx_auto_name_tooltip));
    addLabel(CRect(kX0, 134, kFieldX - 4, 162), Str::tx_mode, Role::Label);
    addParamMenu(CRect(kFieldX, 134, 384, 162), kParamMode, {tr(Str::tx_mode_independent), tr(Str::tx_mode_shared)});
    addLabel(CRect(392, 134, 532, 162), Str::tx_plugin_channels, Role::Label)->setHoriAlign(kRightText);
    std::vector<std::string> layouts;
    for (const BusLayout& l : kBusLayouts) layouts.emplace_back(l.width == 0 ? tr(Str::tx_set_by_daw) : l.name);
    layouts[1] = tr(Str::mono);
    layouts[2] = tr(Str::stereo);
    addParamMenu(CRect(544, 134, kX1, 162), kParamBusLayout, layouts)->setTooltipText(tr(Str::tx_plugin_channels_tooltip));

    // ---- level
    addLabel(CRect(kX0, 298, kFieldX - 4, 322), Str::tx_level, Role::Label);
    addParamSlider(CRect(kFieldX, 300, 420, 320), CRect(430, 298, 500, 322), kParamGain, {kGainMinDb, kGainMaxDb, 1, "dB", true});
    addParamCheck(CRect(540, 298, kX1, 322), kParamMute, Str::tx_mute);

    // ---- channels
    std::vector<std::string> counts{tr(Str::tx_all_channels), tr(Str::tx_mono_mix)}, channels;
    for (int i = 2; i <= kMaxCh; ++i) counts.push_back(std::to_string(i));
    for (int i = 1; i <= kMaxCh; ++i) channels.push_back(tr(Str::rx_channel_n, {std::to_string(i)}));
    addLabel(CRect(kX0, 332, kFieldX - 4, 360), Str::tx_channels, Role::Label);
    addParamMenu(CRect(kFieldX, 332, 330, 360), kParamCount, counts);
    addLabel(CRect(336, 332, 452, 360), Str::tx_first_channel, Role::Label)->setHoriAlign(kRightText);
    addParamMenu(CRect(462, 332, 562, 360), kParamFirstChannel, channels);
    nextFree_ = addButton(CRect(582, 332, kX1, 360), kTagNextFree, Str::tx_next_free);
    nextFree_->setTooltipText(tr(Str::tx_next_free_tooltip));

    map_ = new omtui::ChannelMapView(CRect(kX0, 374, kX1, 396), this, kTagMap, themePointer());
    addView(map_);
    mapping_ = addLabel(CRect(kX0, 402, kX1, 424), "", Role::Dim);
    meters_ = new omtui::MeterView(CRect(kX0, 432, kX1, 568), themePointer());
    addView(meters_);
}

void SendEditor::contentRemoved() {
    nameEdit_ = nullptr;
    autoName_ = nextFree_ = nullptr;
    mapping_ = nullptr;
    map_ = nullptr;
    meters_ = nullptr;
}

void SendEditor::onControl(int tag, CControl* control) {
    SendController* c = ctrl();
    switch (tag) {
        case kTagName:
            c->setCustomName(nameEdit_->getText().getString());
            break;
        case kTagAutoName:
            if (control->getValue() > 0.5f) c->setCustomName("");
            break;
        case kTagNextFree:
            if (control->getValue() > 0.5f && c->shared())
                if (const int ch = c->nextFreeChannel(); ch >= 0)
                    c->editParameter(kParamFirstChannel, listNormFromIndex(ch, kMaxCh));
            break;
        case kTagMap:
            if (c->shared())
                c->editParameter(kParamFirstChannel, listNormFromIndex(static_cast<int>(control->getValue() + 0.5f), kMaxCh));
            break;
        default: break;
    }
}

// ----------------------------------------------------------------- update ---
void SendEditor::updateContent() {
    ctrl()->requestStatus();  // answered synchronously or on the next tick
    updateName();
    updateStatusAndNotice();
    updateChannels();
}

void SendEditor::updateName() {
    SendController* c = ctrl();
    if (getFrame()->getFocusView() != nameEdit_) {  // not while the user types
        const std::string shown = announcedName(c->customName());  // what the network sees ("Mix 2-0" for "Mix 2.0")
        if (nameEdit_->getText().getString() != shown) nameEdit_->setText(shown.c_str());
        const std::string hint = tr(Str::tx_name_hint, {c->automaticName()});
        if (nameEdit_->getPlaceholderString().getString() != hint) {
            nameEdit_->setPlaceholderString(hint.c_str());
            nameEdit_->invalid();
        }
    }
    setEnabled(paramControl(kParamFirstChannel), c->shared());
    setEnabled(nextFree_, c->shared());
    setEnabled(autoName_, !c->customName().empty());
}

void SendEditor::updateStatusAndNotice() {
    SendController* c = ctrl();
    const UiStatus& s = c->status();

    bool overlap = false;
    for (int i = s.first; i < s.first + s.count; ++i) overlap = overlap || s.map[static_cast<size_t>(i)] == kChOverlap;
    // More channels asked for than fit between the first one and 32.
    const int countIndex = listIndexFromNorm(c->getParamNormalized(kParamCount), kCountEntries);
    const bool cut = s.hasRoute && s.count < std::min(kMaxCh, countIndex == 0 ? s.trackChannels : countIndex);

    std::string l1, l2, l3, notice;
    StatusKind kind = StatusKind::Neutral;
    if (!s.valid) {
        l1 = tr(Str::waiting_engine);
    } else if (!s.hasRoute) {
        l1 = tr(Str::tx_ready) + std::string(kDot) + s.wanted;
        l2 = tr(Str::tx_ready_detail);
    } else {
        const bool sending = s.available && s.running && !s.offline;
        l1 = tr(!s.available ? Str::tx_state_unavailable
                : s.offline  ? Str::tx_state_paused
                : s.running  ? Str::tx_state_sending
                             : Str::tx_state_idle);
        l1 += kDot + (s.address.empty() ? s.name : s.address) + kDot +
              tr(Str::channels_at_rate, {std::to_string(s.channels), fmt("%.0f", s.outRate > 0 ? s.outRate : s.hostRate)});
        kind = !s.available ? StatusKind::Bad : sending ? StatusKind::Good : StatusKind::Pending;
        // omt_send_connections counts TCP connections, not receivers: OBS opens
        // two, and all the OMT Receive of a DAW share one. So the text only says
        // whether somebody receives; the number goes apart, as technical data.
        l2 = tr(s.connections == 0 ? Str::tx_receivers_none : Str::tx_receivers_some);
        if (s.connections > 0) l2 += kDot + tr(Str::tx_connections, {std::to_string(s.connections)});
        l2 += "     " + tr(Str::tx_frames, {std::to_string(s.frames), std::to_string(s.overruns)});
        l3 = !c->shared()          ? std::string(tr(Str::tx_independent))
             : s.contributors == 1 ? std::string(tr(Str::tx_shared_1))
                                   : tr(Str::tx_shared_n, {std::to_string(s.contributors)});
        l3 += kDot + std::string(tr(s.hostTimeAligned ? Str::aligned_host_time : Str::aligned_order));
    }
    if (s.valid) {
        if (!l3.empty()) l3 += kDot;
        l3 += s.backend.empty() ? std::string(tr(Str::backend_unknown)) : s.backend.substr(0, s.backend.find(" ("));  // without the path of the library
        // Least to most important; the last one wins.
        if (s.hasRoute && !s.running) notice = tr(Str::tx_warn_not_processing);
        if (cut) notice = tr(Str::tx_warn_cut, {std::to_string(s.count), std::to_string(kMaxCh)});
        if (s.hasRoute && !c->shared() && s.name != s.wanted) notice = tr(Str::tx_warn_name_used, {s.wanted, s.name});
        if (overlap) notice = tr(Str::tx_warn_overlap);
        if (s.offline) notice = tr(Str::tx_warn_offline);
        if (!s.backendOk) notice = s.backendError.empty() ? std::string(tr(Str::libomt_missing)) : tr(Str::libomt_missing_why, {s.backendError});
    }
    setStatus(kind, l1, l2, l3);
    setStatusTooltip(1, s.valid && s.hasRoute && s.connections > 0 ? tr(Str::tx_connections_tooltip) : nullptr);
    setNotice(notice.empty() ? NoticeKind::None : NoticeKind::Warning, notice);
}

void SendEditor::updateChannels() {
    SendController* c = ctrl();
    const UiStatus& s = c->status();
    map_->setMap(s.map, c->shared());
    std::string text;
    if (s.count > 0) {
        const bool mono = listIndexFromNorm(c->getParamNormalized(kParamCount), kCountEntries) == 1 && s.trackChannels >= 2;
        text = mono ? tr(Str::tx_map_mono, {range(s.first, 1)})
                    : tr(Str::tx_map, {range(0, std::min(s.count, s.trackChannels)), range(s.first, s.count)});
        if (!mono && s.count > s.trackChannels) text = tr(Str::tx_map_track_has, {text, std::to_string(s.trackChannels)});
        if (c->shared()) text = tr(Str::tx_map_legend, {text});
    }
    mapping_->setText(text.c_str());
    std::vector<std::string> labels;
    for (int i = 0; i < s.count; ++i) labels.push_back(std::to_string(s.first + i + 1));
    meters_->setStyle(s.count <= 2);
    meters_->setData(s.meters.data(), s.count, std::move(labels));
}

}  // namespace omtsend
