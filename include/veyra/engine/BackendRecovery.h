#pragma once
#include "veyra/engine/EnhancementSettings.h"
#include "veyra/engine/FrameGenerationSelection.h"

namespace veyra::engine {
enum class FailedBackend { None, Infrastructure, OpticalFlow, NgxCore, Nr, Sr, Fg, VideoHdr };
// NGX 310.9.1 definitions. A failure on 566.07 alone does not establish a
// universal minimum driver. Preserve the real result and suggest recovery.
constexpr const wchar_t* ngxFailureHint(uint64_t result) {
    switch(uint32_t(result)) {
    case 0xBAD00002:return L"平台或驱动初始化失败；请更新 NVIDIA 驱动或选择兼容运行库";
    case 0xBAD00001:return L"显卡、驱动或运行库不支持所选功能";
    default:return L"初始化失败；详细原因见诊断日志";
    }
}
// amdNr: the adapter is AMD, where NR runs on the lmxxf runtime (the graph
// selects it for every NR layer; an unsupported RX model fails in its own
// open/admits and is reported like any other NR backend failure).
inline bool disableUnsupportedNvidiaEffects(EnhancementSettings& settings,bool nvidia,bool amdNr=false){
    if(nvidia)return false;
    const auto before=settings;
    if(!amdNr)settings.nr=false;
    // NVOF does not exist on these adapters; NR motion uses AMD FidelityFX flow.
    if(amdNr&&settings.nr&&settings.opticalFlowBackend==OpticalFlowBackend::Nvidia)
        settings.opticalFlowBackend=OpticalFlowBackend::AmdFidelityFx;
    settings.videoHdr.enabled=false;
    // AMD FSR upscaling is vendor neutral and must survive the NVIDIA-only
    // normalization; every other SR backend is NGX-only. It survives only when
    // the user turned SR on: FSR is the AMD default backend, so assigning the
    // backend test here switched SR on at every graph build (2.1.0 field
    // report: SR could not be turned off on AMD). A legacy DLSS SR (quality 0)
    // survives too: it runs as FSR, remapped where settings become a graph
    // (describeStages), so it counts as vendor-neutral here.
    settings.sr=settings.sr&&(settings.videoSrQuality==0||vendorNeutralVideoSr(settings.videoSrQuality));
    if(settings.frameGenerationBackend==FrameGenerationBackend::Dlss)settings.multiplier=1;
    return settings!=before;
}
// A stage that only an NVIDIA adapter can run is still requested: NR outside
// the AMD runtime, SR other than FSR, and frame generation other than the
// cross-vendor XeSS/FSR providers. The removed NVIDIA VFG backend no longer
// names an NVIDIA-only stage: a setting that still asks for it runs as
// PushFlow (describeStages remaps it), so it counts as cross-vendor here. The
// removed DLSS SR does the same: a saved quality 0 runs as FSR, so it is not
// an NVIDIA-only request.
inline bool nvidiaOnlyStagesRequested(bool nr,bool sr,bool fg,const EnhancementSettings& settings,bool amdNr){
    return (nr&&!amdNr)||(sr&&settings.videoSrQuality!=0&&!vendorNeutralVideoSr(settings.videoSrQuality))||
        (fg&&!crossVendorFrameGeneration(settings.frameGenerationBackend)&&
         settings.frameGenerationBackend!=FrameGenerationBackend::Vfg);
}
inline const wchar_t* backendFailureName(FailedBackend backend) {
    switch(backend){
    case FailedBackend::OpticalFlow:return L"光流";
    case FailedBackend::NgxCore:return L"NGX 核心";
    case FailedBackend::Nr:return L"NR";
    case FailedBackend::Sr:return L"超分";
    case FailedBackend::Fg:return L"帧生成";
    case FailedBackend::VideoHdr:return L"RTX Video HDR";
    default:return L"GPU / 输入 / 显示资源";
    }
}
// Disable only the failed feature and its consumers. Never substitute zero
// motion for a failed optical-flow backend while claiming normal enhancement.
// available: which frame-generation fallback targets exist on this machine
// (the driver's AMF FRC runtime, the PushFlow runtime files); the default is
// none, which keeps the old behaviour of turning frame generation off.
inline bool disableFailedBackend(EnhancementSettings& settings,FailedBackend backend,
    const FrameGenerationAvailability& available=FrameGenerationAvailability{}){
    const auto before=settings;
    switch(backend){
    case FailedBackend::VideoHdr:settings.videoHdr.enabled=false;break;
    case FailedBackend::Nr:settings.nr=false;break;
    case FailedBackend::Sr:settings.sr=false;break;
    // FSR 4 ML needs an RX 9000 whose driver provider offers the ML version.
    // Without it FSR 3.1 (any DirectX 12 GPU) keeps 2X frame generation running
    // instead of turning it off; the caller says so. On AMD a failing FSR 3.1
    // then falls to the driver's FRC, then to PushFlow, when the caller says
    // they are installed (available); otherwise frame generation turns off as
    // before. Each event switches at most one step down, so the chain cannot
    // loop: Fsr4, Fsr, AmdFrc or PushFlow, off.
    case FailedBackend::Fg:
        if(settings.frameGenerationBackend==FrameGenerationBackend::Fsr4)settings.frameGenerationBackend=FrameGenerationBackend::Fsr;
        else if(settings.frameGenerationBackend==FrameGenerationBackend::Fsr&&available.amdFrc)settings.frameGenerationBackend=FrameGenerationBackend::AmdFrc;
        else if(settings.frameGenerationBackend==FrameGenerationBackend::Fsr&&available.pushFlow)settings.frameGenerationBackend=FrameGenerationBackend::PushFlow;
        else settings.multiplier=1;
        break;
    case FailedBackend::NgxCore:
        settings.videoHdr.enabled=false;
        settings.nr=settings.sr=false;
        if(settings.frameGenerationBackend==FrameGenerationBackend::Dlss)settings.multiplier=1;
        break;
    case FailedBackend::OpticalFlow:
        settings.nr=false;settings.multiplier=1;
        // The temporal SR backends this fork builds (FSR, and the legacy DLSS
        // SR value 0 that runs as FSR) reset their accumulation on failed flow
        // and reconstruct with zero guidance, so a flow failure never turns
        // SR off; RTX Video SR is spatial.
        break;
    default:return false;
    }
    return settings!=before;
}
}
