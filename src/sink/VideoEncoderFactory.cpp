#include "veyra/sink/VideoEncoder.h"
#include "veyra/gfx/D3D12DeviceContext.h"
#include "veyra/pipeline/EnhanceGraph.h"
#include "veyra/Log.h"

#include <format>

namespace veyra::sink {
// Defined in MfVideoEncoder.cpp (kept out of the header: the MFT details are an
// implementation concern of this sink library).
std::unique_ptr<VideoEncoder> createMediaFoundationEncoder();
#ifdef VEYRA_HAS_AMF
// Defined in AmdVcnEncoder.cpp (the AMF SDK headers stay behind the guard).
std::unique_ptr<VideoEncoder> createAmdVcnEncoder();
#endif

std::unique_ptr<VideoEncoder> openVideoEncoder(gfx::D3D12DeviceContext& ctx,gfx::CommandSlotRing& ring,pipeline::EnhanceGraph& graph,
                                              const EncoderConfig& config,PacketWriter writer,std::wstring& detail){
    detail.clear();
    EncoderConfig request=config;request.adapterVendorId=ctx.adapter().vendorId;
    // HDR (HEVC Main10) has no encoder in this fork: the AMF VCN and the
    // Media Foundation MFT paths are 8-bit 4:2:0 only, so an HDR export fails
    // loudly instead of writing a silently tone-mapped file.
    if(graph.hdrOutput()){
        detail=L"HDR（10bit）导出本版本不支持：当前编码器只有 8bit。请关闭 HDR 输出后再导出";
        log::error("export","HDR export refused: the encoders are 8-bit only in this fork");
        return nullptr;
    }
    // AMD adapter: the driver's AMF runtime drives the VCN hardware encoder
    // directly (zero-copy: the frame never round-trips to the CPU, unlike the
    // Media Foundation MFT which takes system-memory NV12). 8-bit only, like
    // the MFT path; if the driver refuses, the MFT below is the fallback.
    std::wstring amdError;
#ifdef VEYRA_HAS_AMF
    if(ctx.adapter().vendorId==0x1002){
        auto amfVcn=createAmdVcnEncoder();
        if(amfVcn->open(ctx,ring,graph,request,writer)){
            log::info("export",std::format("encoder selected={}",std::string(encoderBackendName(amfVcn->backend()))));
            return amfVcn;
        }
        amdError=amfVcn->lastError();
        log::warn("export","AMD VCN (AMF) session unavailable; falling back to the Media Foundation hardware encoder");
    }
#endif
    auto mf=createMediaFoundationEncoder();
    if(mf->open(ctx,ring,graph,request,writer)){
        log::info("export",std::format("encoder selected={}",std::string(encoderBackendName(mf->backend()))));
        return mf;
    }
    detail=amdError.empty()?std::format(L"系统编码器初始化失败：{}",mf->lastError())
        :std::format(L"编码器初始化失败；AMD VCN：{}；系统编码器：{}",amdError,mf->lastError());
    return nullptr;
}
} // namespace veyra::sink
