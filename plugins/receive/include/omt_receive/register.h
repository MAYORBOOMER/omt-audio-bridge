// SPDX-License-Identifier: MIT
// OMT Receive - entry point for the shared factory in plugins/bridge.
#pragma once

namespace Steinberg {
class CPluginFactory;
}

namespace omtreceive {

/// Registers the OMT Receive classes (Insert and Multi variants, each with its
/// processor and controller) in the module's factory. Called once from
/// plugins/bridge/source/bridge_factory.cpp. `version` is the module version
/// string, e.g. "0.1.0".
void registerClasses(Steinberg::CPluginFactory& factory, const char* version);

}  // namespace omtreceive
