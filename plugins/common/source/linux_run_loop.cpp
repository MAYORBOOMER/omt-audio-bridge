// SPDX-License-Identifier: MIT
#include "linux_run_loop.h"

#include <algorithm>
#include <vector>

#include "base/source/fobject.h"
#include "pluginterfaces/gui/iplugview.h"
#include "vstgui/lib/platform/iplatformframecallback.h"
#include "vstgui/lib/platform/platform_x11.h"

namespace omtui {

namespace {

/// Passes the host's calls (Interface) to a VSTGUI handler.
class EventRelay final : public Steinberg::FObject, public Steinberg::Linux::IEventHandler {
public:
    explicit EventRelay(VSTGUI::IEventHandler* t) : target(t) {}
    void PLUGIN_API onFDIsSet(Steinberg::Linux::FileDescriptor) override { target->onEvent(); }
    VSTGUI::IEventHandler* const target;
    DELEGATE_REFCOUNT(Steinberg::FObject)
    DEFINE_INTERFACES
        DEF_INTERFACE(Steinberg::Linux::IEventHandler)
    END_DEFINE_INTERFACES(Steinberg::FObject)
};
class TimerRelay final : public Steinberg::FObject, public Steinberg::Linux::ITimerHandler {
public:
    explicit TimerRelay(VSTGUI::ITimerHandler* t) : target(t) {}
    void PLUGIN_API onTimer() override { target->onTimer(); }
    VSTGUI::ITimerHandler* const target;
    DELEGATE_REFCOUNT(Steinberg::FObject)
    DEFINE_INTERFACES
        DEF_INTERFACE(Steinberg::Linux::ITimerHandler)
    END_DEFINE_INTERFACES(Steinberg::FObject)
};

class HostRunLoop final : public VSTGUI::IRunLoop, public VSTGUI::AtomicReferenceCounted {
public:
    explicit HostRunLoop(Steinberg::FUnknown* host) : host_(host) {}

    bool registerEventHandler(int fd, VSTGUI::IEventHandler* h) override {
        auto relay = Steinberg::owned(new EventRelay(h));
        if (!host_ || host_->registerEventHandler(relay, fd) != Steinberg::kResultTrue) return false;
        events_.push_back(relay);
        return true;
    }
    bool unregisterEventHandler(VSTGUI::IEventHandler* h) override {
        return drop(events_, h, [this](EventRelay* r) { host_->unregisterEventHandler(r); });
    }
    bool registerTimer(uint64_t interval, VSTGUI::ITimerHandler* h) override {
        auto relay = Steinberg::owned(new TimerRelay(h));
        if (!host_ || host_->registerTimer(relay, interval) != Steinberg::kResultTrue) return false;
        timers_.push_back(relay);
        return true;
    }
    bool unregisterTimer(VSTGUI::ITimerHandler* h) override {
        return drop(timers_, h, [this](TimerRelay* r) { host_->unregisterTimer(r); });
    }

private:
    template <class List, class Handler, class Unregister>
    static bool drop(List& list, Handler* h, Unregister unregister) {
        const auto it = std::find_if(list.begin(), list.end(), [h](const auto& r) { return r->target == h; });
        if (it == list.end()) return false;
        unregister(it->get());
        list.erase(it);
        return true;
    }
    Steinberg::FUnknownPtr<Steinberg::Linux::IRunLoop> host_;
    std::vector<Steinberg::IPtr<EventRelay>> events_;
    std::vector<Steinberg::IPtr<TimerRelay>> timers_;
};

}  // namespace

std::unique_ptr<VSTGUI::IPlatformFrameConfig> linuxFrameConfig(Steinberg::IPlugFrame* host) {
    auto config = std::make_unique<VSTGUI::X11::FrameConfig>();
    config->runLoop = VSTGUI::makeOwned<HostRunLoop>(host);
    return config;
}

}  // namespace omtui
