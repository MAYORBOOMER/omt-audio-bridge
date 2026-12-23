// SPDX-License-Identifier: MIT
#include "omt_send/register.h"

#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "public.sdk/source/main/pluginfactory.h"
#include "send_controller.h"
#include "send_ids.h"
#include "send_processor.h"

namespace omtsend {

using namespace Steinberg;

void registerClasses(CPluginFactory& factory, const char* version) {
    TUID procId, ctrlId;
    kProcessorUID.toTUID(procId);
    kControllerUID.toTUID(ctrlId);
    static PClassInfo2 proc(procId, PClassInfo::kManyInstances, kVstAudioEffectClass, kName, Vst::kDistributable,
                            kCategory, nullptr, version, kVstVersionString);
    static PClassInfo2 ctrl(ctrlId, PClassInfo::kManyInstances, kVstComponentControllerClass, "OMT Send Controller", 0,
                            "", nullptr, version, kVstVersionString);
    factory.registerClass(&proc, SendProcessor::create);
    factory.registerClass(&ctrl, SendController::create);
}

}  // namespace omtsend
