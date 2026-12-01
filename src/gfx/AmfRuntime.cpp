// SPDX-License-Identifier: GPL-3.0-only
#include "veyra/gfx/AmfRuntime.h"

#ifdef VEYRA_HAS_AMF
#include "veyra/Log.h"
#include "core/Trace.h"

#include <windows.h>

#include <filesystem>
#include <format>
#include <mutex>

namespace veyra::gfx {
namespace {
// AMFInit returns the one factory the process uses; the runtime DLL stays
// loaded for the process lifetime and there is no shutdown call.
const AmfRuntime& load() {
    static AmfRuntime r;
    static std::once_flag once;
    std::call_once(once, [&] {
        // AMF reflects its kernels with d3dcompiler_47.dll; only the System32
        // copy can. The copy next to the program (Qt's 6.3.9600) makes the
        // reflection return E_INVALIDARG and every component fails to init.
        HMODULE compiler = GetModuleHandleW(L"d3dcompiler_47.dll");
        if (!compiler)
            compiler = LoadLibraryExW(L"d3dcompiler_47.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        wchar_t compilerPath[MAX_PATH]{};
        wchar_t systemPath[MAX_PATH]{};
        if (compiler)
            GetModuleFileNameW(compiler, compilerPath, MAX_PATH);
        GetSystemDirectoryW(systemPath, MAX_PATH);
        r.compiler = compilerPath;
        std::error_code ec;
        r.systemCompiler = compiler && std::filesystem::equivalent(std::filesystem::path(compilerPath).parent_path(),
            systemPath, ec);
        if (!r.systemCompiler)
            veyra::log::warn("amf-runtime", "d3dcompiler_47.dll is not the system copy; AMF kernels may fail to load: " +
                std::filesystem::path(compilerPath).string());
        // Only the driver's copy in System32; never the one next to the program.
        HMODULE module = LoadLibraryExW(AMF_DLL_NAME, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!module) {
            r.failure = "AMF runtime not loaded";
            veyra::log::warn("amf-runtime", "amfrt64.dll not found in System32 (AMD driver missing or outdated)");
            return;
        }
        auto query = reinterpret_cast<AMFQueryVersion_Fn>(GetProcAddress(module, AMF_QUERY_VERSION_FUNCTION_NAME));
        auto init = reinterpret_cast<AMFInit_Fn>(GetProcAddress(module, AMF_INIT_FUNCTION_NAME));
        amf_uint64 installed = 0;
        if (query)
            query(&installed);
        r.version = std::format("{}.{}.{}.{}", AMF_GET_MAJOR_VERSION(installed), AMF_GET_MINOR_VERSION(installed),
            AMF_GET_SUBMINOR_VERSION(installed), AMF_GET_BUILD_VERSION(installed));
        // AMF refuses versions it is older than; ask for the older of the two.
        const amf_uint64 requested = installed && installed < AMF_FULL_VERSION ? installed : AMF_FULL_VERSION;
        const AMF_RESULT result = init ? init(requested, &r.factory) : AMF_FAIL;
        if (result != AMF_OK || !r.factory) {
            r.factory = nullptr;
            r.failure = "AMFInit failed";
            veyra::log::error("amf-runtime",
                std::format("AMFInit failed result={} runtime={}", int(result), r.version));
            return;
        }
        // Diagnostics only: VEYRA_AMF_TRACE=<file> writes AMF's own debug
        // trace there when the kernel fails to load.
        wchar_t tracePath[MAX_PATH]{};
        amf::AMFTrace* trace = nullptr;
        if (GetEnvironmentVariableW(L"VEYRA_AMF_TRACE", tracePath, MAX_PATH) && r.factory->GetTrace(&trace) == AMF_OK && trace) {
            trace->SetPath(tracePath);
            trace->EnableWriter(AMF_TRACE_WRITER_FILE, true);
            trace->SetGlobalLevel(AMF_TRACE_DEBUG);
            trace->SetWriterLevel(AMF_TRACE_WRITER_FILE, AMF_TRACE_DEBUG);
            veyra::log::info("amf-runtime", "AMF trace enabled (VEYRA_AMF_TRACE)");
        }
    });
    return r;
}
}
const AmfRuntime& amfRuntime() { return load(); }
}
#endif
