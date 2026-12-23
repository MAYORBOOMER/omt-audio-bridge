// SPDX-License-Identifier: MIT
// Linux only (to test the editors in a real window, e.g. with the SDK's
// editorhost under Xvfb): VSTGUI needs the host's run loop there.
#pragma once

#include <memory>

namespace Steinberg {
class IPlugFrame;
}
namespace VSTGUI {
class IPlatformFrameConfig;
}

namespace omtui {
std::unique_ptr<VSTGUI::IPlatformFrameConfig> linuxFrameConfig(Steinberg::IPlugFrame* host);
}
