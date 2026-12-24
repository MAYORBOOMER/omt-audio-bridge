// SPDX-License-Identifier: MIT
#include "receive_editor.h"

#include <algorithm>

#include "omtaudio/omtaudio.h"
#include "receive_controller.h"
#include "receive_ids.h"

namespace omtreceive {

using namespace VSTGUI;
using namespace omtui;
using Steinberg::Vst::ParamID;

namespace {

enum { kTagSourceMenu = 1000, kTagRefresh, kTagAddress };

const char* kDot = "  \xE2\x80\xA2  ";  // bullet

Str stateName(int s) {
    switch (s) {
        case 1: return Str::rx_state_connecting;
        case 2: return Str::rx_state_connected;
        case 3: return Str::rx_state_no_signal;
        default: return Str::rx_state_unavailable;
    }
}

}  // namespace

ReceiveEditor::ReceiveEditor(ReceiveController* controller) : EditorBase(controller) {}

ReceiveController* ReceiveEditor::ctrl() const { return static_cast<ReceiveController*>(getController()); }
const char* ReceiveEditor::title() const { return ctrl()->variant() == Variant::Insert ? kInsertName : kMultiName; }
Str ReceiveEditor::subtitle() const {
    return ctrl()->variant() == Variant::Insert ? Str::rx_subtitle_insert : Str::rx_subtitle_multi;
}
int ReceiveEditor::themeIndex() const { return ctrl() ? ctrl()->theme() : 0; }
void ReceiveEditor::selectTheme(int index) { ctrl()->setTheme(index); }
void ReceiveEditor::editParameter(ParamID id, double normalized, bool gesture) { ctrl()->editParameter(id, normalized, gesture); }
double ReceiveEditor::defaultNormalized(ParamID id) const { return defaultNorm(id); }

// ------------------------------------------------------------------ views ---
void ReceiveEditor::buildContent() {
    const bool insert = ctrl()->variant() == Variant::Insert;

    // ---- source
    addLabel(CRect(kX0, 96, kFieldX - 4, 124), Str::rx_source, Role::Label);
    sourceMenu_ = addMenu(CRect(kFieldX, 96, 570, 124), kTagSourceMenu, {tr(Str::rx_source_none)});
    addButton(CRect(582, 96, 690, 124), kTagRefresh, Str::rx_refresh);
    addLabel(CRect(kX0, 134, kFieldX - 4, 162), Str::rx_address, Role::Label);
    addressEdit_ = addTextField(CRect(kFieldX, 134, 570, 162), kTagAddress);
    addressEdit_->setPlaceholderString(tr(Str::rx_address_hint));
    addLabel(CRect(582, 134, kX1, 162), Str::rx_manual_entry, Role::Dim);

    // ---- common controls
    addLabel(CRect(kX0, 298, kFieldX - 4, 322), Str::rx_gain, Role::Label);
    addParamSlider(CRect(kFieldX, 300, 420, 320), CRect(430, 298, 490, 322), kParamGain, {kGainMinDb, kGainMaxDb, 1, "dB", true});
    addParamCheck(CRect(540, 298, 650, 322), kParamMute, Str::rx_mute);
    addLabel(CRect(kX0, 330, kFieldX - 4, 354), Str::rx_latency, Role::Label);
    addParamSlider(CRect(kFieldX, 332, 420, 352), CRect(430, 330, 490, 354), kParamLatency, {kLatencyMinMs, kLatencyMaxMs, 0, "ms"});
    latencyInfo_ = addLabel(CRect(490, 330, kX1, 354), "", Role::Dim);

    // ---- mapping of each variant
    std::vector<std::string> channels;
    for (int i = 1; i <= kMaxSourceChannels; ++i) channels.push_back(tr(Str::rx_channel_n, {std::to_string(i)}));
    const double y0 = 366, y1 = 394;
    if (insert) {
        addLabel(CRect(kX0, y0, kFieldX - 4, y1), Str::rx_mode, Role::Label);
        addParamMenu(CRect(kFieldX, y0, 258, y1), kParamInsertMode, {tr(Str::rx_mode_replace), tr(Str::rx_mode_mix)});
        addLabel(CRect(268, y0, 334, y1), Str::rx_channels, Role::Label);
        // One entry per ChannelMode: the menu must have as many as the parameter.
        addParamMenu(CRect(336, y0, 490, y1), kParamChannelCount,
                     {tr(Str::mono), tr(Str::stereo), tr(Str::rx_mix_pairs), tr(Str::rx_mix_center)});
        addLabel(CRect(500, y0, 528, y1), Str::rx_left_mono, Role::Label);
        addParamMenu(CRect(528, y0, 614, y1), kParamSourceLeft, channels);
        addLabel(CRect(622, y0, 634, y1), Str::rx_right, Role::Label);
        addParamMenu(CRect(634, y0, kX1, y1), kParamSourceRight, channels);
    } else {
        // Fixed 16 x stereo buses: no "Outputs" selector (coordinator decision 1).
        addLabel(CRect(kX0, y0, 150, y1), Str::rx_first_channel, Role::Label);
        addParamMenu(CRect(154, y0, 252, y1), kParamFirstChannel, channels);
        addLabel(CRect(268, y0, 380, y1), Str::rx_stereo_mix, Role::Label);
        // One entry per MultiMix value.
        addParamMenu(CRect(382, y0, kX1, y1), kParamMultiMix,
                     {tr(Str::rx_multi_mix_off), tr(Str::rx_multi_mix_pairs), tr(Str::rx_multi_mix_center)});
    }
    mapping_ = addLabel(CRect(kX0, 402, kX1, 424), "", Role::Dim);

    meters_ = new MeterView(CRect(kX0, 432, kX1, 568), themePointer());
    meters_->setStyle(insert);
    addView(meters_);
    menuSources_.clear();
    refreshSources(true);
}

void ReceiveEditor::contentRemoved() {
    sourceMenu_ = nullptr;
    addressEdit_ = nullptr;
    latencyInfo_ = mapping_ = nullptr;
    meters_ = nullptr;
}

void ReceiveEditor::onControl(int tag, CControl* control) {
    ReceiveController* c = ctrl();
    if (tag == kTagSourceMenu) {
        const int idx = static_cast<int>(sourceMenu_->getCurrentIndex());
        if (idx <= 0) c->selectSource("");
        else if (idx - 1 < static_cast<int>(menuSources_.size())) c->selectSource(menuSources_[static_cast<size_t>(idx - 1)]);
        refreshSources(true);
        updateContent();
    } else if (tag == kTagRefresh) {
        if (control->getValue() > 0.5f) refreshSources(true);
    } else if (tag == kTagAddress) {
        std::string text = addressEdit_->getText().getString();
        while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) text.pop_back();
        while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.erase(text.begin());
        if (!text.empty()) {
            c->selectSource(text);
            addressEdit_->setText("");
            refreshSources(true);
            c->requestStatus();
        }
    }
}

void ReceiveEditor::refreshSources(bool force) {
    ReceiveController* c = ctrl();
    if (!c || !sourceMenu_) return;
    std::vector<std::string> found = omtaudio::listSources();
    std::sort(found.begin(), found.end());
    std::string current = c->source();
    // The saved source may be announced with another spelling, e.g. "pc (batería)"
    // for "PC (Batería)". The core opens it if there is only one; show it as chosen.
    if (!current.empty() && std::find(found.begin(), found.end(), current) == found.end()) {
        const std::string key = omtaudio::sourceNameKey(current);
        auto same = [&key](const std::string& s) { return omtaudio::sourceNameKey(s) == key; };
        if (std::count_if(found.begin(), found.end(), same) == 1) current = *std::find_if(found.begin(), found.end(), same);
    }
    std::vector<std::string> entries = found;
    const bool missing = !current.empty() && std::find(found.begin(), found.end(), current) == found.end();
    if (missing) entries.push_back(current);
    if (!force && entries == menuSources_) return;

    menuSources_ = entries;
    sourceMenu_->removeAllEntry();
    sourceMenu_->addEntry(tr(Str::rx_source_none));
    int currentIndex = 0;
    for (size_t i = 0; i < entries.size(); ++i) {
        const bool gone = missing && i + 1 == entries.size();
        sourceMenu_->addEntry((gone ? tr(Str::rx_source_not_visible, {entries[i]}) : entries[i]).c_str());
        if (entries[i] == current) currentIndex = static_cast<int>(i) + 1;
    }
    sourceMenu_->setCurrent(currentIndex);
    sourceMenu_->invalid();
}

// ----------------------------------------------------------------- update ---
void ReceiveEditor::updateContent() {
    ctrl()->requestStatus();  // answered synchronously or on the next tick
    // Every 2 s (discovery does not block), but not under an open menu.
    if (++tick_ % 40 == 0 && !inGesture()) refreshSources(false);
    updateMapping();
    updateStatusAndNotice();
    updateMeters();
}

void ReceiveEditor::updateMapping() {
    ReceiveController* c = ctrl();
    if (c->variant() == Variant::Insert) {
        const int channels = listIndexFromNorm(c->getParamNormalized(kParamChannelCount), kNumChannelModes);
        setEnabled(paramControl(kParamSourceLeft), channels == kChannelsMono || channels == kChannelsStereo);
        setEnabled(paramControl(kParamSourceRight), channels == kChannelsStereo);
        const std::string l = std::to_string(listIndexFromNorm(c->getParamNormalized(kParamSourceLeft), kMaxSourceChannels) + 1);
        const std::string r = std::to_string(listIndexFromNorm(c->getParamNormalized(kParamSourceRight), kMaxSourceChannels) + 1);
        const bool mix = listIndexFromNorm(c->getParamNormalized(kParamInsertMode), 2) == 1;
        const std::string map = channels == kChannelsMono       ? tr(Str::rx_map_mono, {l})
                                : channels == kChannelsStereo   ? tr(Str::rx_map_stereo, {l, r})
                                : channels == kChannelsMixPairs ? tr(Str::rx_map_mix_pairs)
                                                                : tr(Str::rx_map_mix_center);
        mapping_->setText(tr(mix ? Str::rx_map_mixed : Str::rx_map_replaced, {map}).c_str());
        return;
    }
    const int first = listIndexFromNorm(c->getParamNormalized(kParamFirstChannel), kMaxSourceChannels);
    const bool mixOn = listIndexFromNorm(c->getParamNormalized(kParamMultiMix), kNumMultiMix) != kMultiMixOff;
    auto range = [&](int b) {
        const int a = first + b * kMultiBusWidth + 1;
        if (a > kMaxSourceChannels) return std::string("-");
        if (a == kMaxSourceChannels) return std::to_string(a);
        return std::to_string(a) + "-" + std::to_string(a + 1);
    };
    mapping_->setText((mixOn ? tr(Str::rx_buses_mix, {range(1), range(kMultiBuses - 1)})
                             : tr(Str::rx_buses_n, {range(0), range(1), std::to_string(kMultiBuses), range(kMultiBuses - 1)}))
                          .c_str());
}

void ReceiveEditor::updateStatusAndNotice() {
    const UiStatus& s = ctrl()->status();
    const bool connected = s.valid && s.hasSource && s.state == 2;
    // The core may use more than the requested target (host block + 15 ms minimum).
    const double requested = latencyMsFromNorm(ctrl()->getParamNormalized(kParamLatency));
    if (s.valid && s.hasSource && s.effectiveTargetMs > requested + 0.5)
        latencyInfo_->setText(tr(Str::rx_latency_effective, {fmt("%.0f", s.effectiveTargetMs)}).c_str());
    else
        latencyInfo_->setText(connected ? tr(Str::rx_latency_measured, {fmt("%.1f", s.bufferedMs)}).c_str() : tr(Str::rx_latency_target));

    std::string l1, l2, l3, notice;
    StatusKind kind = StatusKind::Neutral;
    if (!s.valid) {
        l1 = tr(Str::waiting_engine);
    } else if (!s.hasSource) {
        l1 = tr(Str::rx_not_connected);
        notice = tr(Str::rx_warn_select);
    } else {
        if (!s.redirectedTo.empty()) {  // the menu shows the router's output; here, where it leads
            const std::string routed = tr(Str::rx_routed_to, {s.redirectedTo});
            l1 = s.state == 2 ? routed : tr(stateName(s.state)) + std::string(kDot) + routed;
        } else if (s.state == 2 && !s.openedAs.empty() && s.openedAs != s.source)
            l1 = tr(Str::rx_connected_as, {s.openedAs});  // announced with another spelling
        else
            l1 = tr(stateName(s.state)) + std::string(kDot) + s.source;
        kind = s.state == 2 ? StatusKind::Good : s.state == 1 ? StatusKind::Pending : StatusKind::Bad;
        if (s.channels > 0) l1 += kDot + tr(Str::channels_at_rate, {std::to_string(s.channels), fmt("%.0f", s.sourceRate)});
        l2 = tr(Str::rx_stats, {fmt("%.1f", s.bufferedMs), fmt("%.0f", s.targetMs), fmt("%+.1f", s.driftPpm),
                                std::to_string(s.underruns), std::to_string(s.resyncs), fmt("%.0f", s.hostRate)});
        l3 = s.users == 1 ? tr(Str::rx_shared_1) : tr(Str::rx_shared_n, {std::to_string(s.users)});
        l3 += kDot + std::string(tr(s.hostTimeAligned ? Str::aligned_host_time : Str::aligned_order)) + kDot +
              tr(Str::rx_jumps, {std::to_string(s.jumps)});
        if (s.state == 3) notice = tr(Str::rx_warn_no_signal);
        if (s.state == 0) notice = tr(Str::rx_warn_unavailable);
    }
    if (s.valid) {
        if (!l3.empty()) l3 += kDot;
        l3 += s.backend.empty() ? std::string(tr(Str::backend_unknown)) : s.backend.substr(0, s.backend.find(" ("));  // without the path of the library
        if (!s.backendOk) notice = s.backendError.empty() ? std::string(tr(Str::libomt_missing)) : tr(Str::libomt_missing_why, {s.backendError});
        if (s.offline) notice = tr(Str::rx_warn_offline);
    }
    setStatus(kind, l1, l2, l3);
    setStatusTooltip(2, s.valid && s.hasSource ? tr(Str::rx_shared_tooltip) : nullptr);
    if (!notice.empty())
        setNotice(NoticeKind::Warning, notice);
    else if (s.valid && s.prefetch)  // REAPER anticipative FX, track not monitored: informative only
        setNotice(NoticeKind::Info, tr(Str::rx_note_prefetch));
    else
        setNotice(NoticeKind::None, "");
}

void ReceiveEditor::updateMeters() {
    ReceiveController* c = ctrl();
    const UiStatus& s = c->status();
    std::vector<std::string> labels;
    int count = s.valid ? s.meterCount : 0;
    if (c->variant() == Variant::Insert) {
        const int channels = listIndexFromNorm(c->getParamNormalized(kParamChannelCount), kNumChannelModes);
        if (count == 0) count = channels == kChannelsMono ? 1 : 2;
        const ParamID ids[] = {kParamSourceLeft, kParamSourceRight};
        for (int i = 0; i < std::min(count, 2); ++i)
            if (channels >= kChannelsMixPairs) labels.emplace_back(i == 0 ? "L" : "R");
            else labels.push_back(tr(Str::rx_channel_n, {std::to_string(listIndexFromNorm(c->getParamNormalized(ids[i]), kMaxSourceChannels) + 1)}));
    } else {
        // One meter per output channel (16 x 2). With Stereo mix, bus 1 shows the mix.
        const int first = listIndexFromNorm(c->getParamNormalized(kParamFirstChannel), kMaxSourceChannels);
        const bool mixOn = listIndexFromNorm(c->getParamNormalized(kParamMultiMix), kNumMultiMix) != kMultiMixOff;
        if (count == 0) count = kMultiBuses * kMultiBusWidth;
        for (int i = 0; i < count; ++i) {
            if (mixOn && i < 2) labels.emplace_back(i == 0 ? "L" : "R");
            else labels.push_back(first + i < kMaxSourceChannels ? std::to_string(first + i + 1) : "-");
        }
    }
    meters_->setData(s.meters.data(), count, std::move(labels));
}

}  // namespace omtreceive
