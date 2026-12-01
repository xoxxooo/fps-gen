#pragma once
// SPDX-License-Identifier: GPL-3.0-only
// Process-wide AMD AMF runtime: the driver's amfrt64.dll (System32), loaded
// once with AMFInit. AMD FRC and the AMD VCN encoder share it; the
// d3dcompiler_47.dll pinning that AMF's kernel reflection needs happens here,
// before the first component asks for a shader.
#ifdef VEYRA_HAS_AMF
#include "core/Factory.h"

#include <string>

namespace veyra::gfx {

struct AmfRuntime {
    amf::AMFFactory* factory = nullptr;
    std::string version;
    std::wstring compiler;       // the d3dcompiler_47.dll AMF used to reflect kernels
    bool systemCompiler = false; // true when that is the System32 copy
    const char* failure = nullptr;
};

// Loads amfrt64.dll from System32 (never the program directory) and calls
// AMFQueryVersion + AMFInit once; later calls return the same runtime.
// factory stays null and failure explains why when the AMD runtime is absent.
const AmfRuntime& amfRuntime();

}
#endif
