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

// Chosen by Miguel (2026-12-23), refines coordinator decision 5. DAWs group
// plugins by vendor and use it for preset folders: never change after release.
// Straight ASCII apostrophe on purpose.
#define OMTAUDIO_VENDOR "Mayor Boomer's Plugins"
#define OMTAUDIO_URL "https://github.com/MAYORBOOMER/omt-audio-bridge"
#define OMTAUDIO_EMAIL "mailto:mayorboomer@gmail.com"

BEGIN_FACTORY(OMTAUDIO_VENDOR, OMTAUDIO_URL, OMTAUDIO_EMAIL, PFactoryInfo::kUnicode)

    omtreceive::registerClasses(*gPluginFactory, OMTAUDIO_BRIDGE_VERSION);

#if defined(OMTAUDIO_BRIDGE_HAS_SEND) && OMTAUDIO_BRIDGE_HAS_SEND
    omtsend::registerClasses(*gPluginFactory, OMTAUDIO_BRIDGE_VERSION);  // Chat 3
#endif

END_FACTORY
