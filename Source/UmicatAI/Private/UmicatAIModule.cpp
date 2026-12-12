// Copyright (c) 2026 Colorface Inc. MIT License.
#include "Modules/ModuleManager.h"

// Every UE module needs a module-implementation object, even one with no custom
// startup. Without this the dylib loads but the module fails to initialize at
// runtime ("could not be initialized successfully after it was loaded").
IMPLEMENT_MODULE(FDefaultModuleImpl, UmicatAI);
