// SPDX-License-Identifier: MIT
// OMT Audio Bridge - VST3 module factory ("OMT Audio Bridge.vst3").
// Each plugin library registers its own classes; see plugins/bridge/CMakeLists.txt.
#include "public.sdk/source/main/pluginfactory.h"

#include "omt_receive/register.h"
#if defined(OMTAUDIO_BRIDGE_HAS_SEND) && OMTAUDIO_BRIDGE_HAS_SEND
#include "omt_send/register.h"
#endif

#ifndef OMTAUDIO_BRIDGE_VERSION
#define OMTAUDIO_BRIDGE_VERSION "0.0.0"
#endif

#define OMTAUDIO_VENDOR "OMT Audio Bridge"
#define OMTAUDIO_URL "https://github.com/"
#define OMTAUDIO_EMAIL "mailto:"

BEGIN_FACTORY(OMTAUDIO_VENDOR, OMTAUDIO_URL, OMTAUDIO_EMAIL, PFactoryInfo::kUnicode)

    omtreceive::registerClasses(*gPluginFactory, OMTAUDIO_BRIDGE_VERSION);

#if defined(OMTAUDIO_BRIDGE_HAS_SEND) && OMTAUDIO_BRIDGE_HAS_SEND
    omtsend::registerClasses(*gPluginFactory, OMTAUDIO_BRIDGE_VERSION);  // Chat 3
#endif

END_FACTORY
