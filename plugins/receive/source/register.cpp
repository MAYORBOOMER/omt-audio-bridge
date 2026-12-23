// SPDX-License-Identifier: MIT
#include "omt_receive/register.h"

#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "public.sdk/source/main/pluginfactory.h"
#include "receive_controller.h"
#include "receive_ids.h"
#include "receive_processor.h"

namespace omtreceive {

using namespace Steinberg;
using namespace Steinberg::Vst;

void registerClasses(CPluginFactory& factory, const char* version) {
    TUID insertProcId, insertCtrlId, multiProcId, multiCtrlId;
    kInsertProcessorUID.toTUID(insertProcId);
    kInsertControllerUID.toTUID(insertCtrlId);
    kMultiProcessorUID.toTUID(multiProcId);
    kMultiControllerUID.toTUID(multiCtrlId);
    // PClassInfo2 copies the strings; the factory keeps its own copy of the infos.
    static PClassInfo2 insertProc(insertProcId, PClassInfo::kManyInstances,
                                  kVstAudioEffectClass, kInsertName, Vst::kDistributable, kInsertCategory,
                                  nullptr, version, kVstVersionString);
    static PClassInfo2 insertCtrl(insertCtrlId, PClassInfo::kManyInstances,
                                  kVstComponentControllerClass, "OMT Receive Controller", 0, "", nullptr,
                                  version, kVstVersionString);
    static PClassInfo2 multiProc(multiProcId, PClassInfo::kManyInstances,
                                 kVstAudioEffectClass, kMultiName, Vst::kDistributable, kMultiCategory,
                                 nullptr, version, kVstVersionString);
    static PClassInfo2 multiCtrl(multiCtrlId, PClassInfo::kManyInstances,
                                 kVstComponentControllerClass, "OMT Receive Multi Controller", 0, "", nullptr,
                                 version, kVstVersionString);

    factory.registerClass(&insertProc, ReceiveProcessor::createInsert);
    factory.registerClass(&insertCtrl, ReceiveController::createInsert);
    factory.registerClass(&multiProc, ReceiveProcessor::createMulti);
    factory.registerClass(&multiCtrl, ReceiveController::createMulti);
}

}  // namespace omtreceive
