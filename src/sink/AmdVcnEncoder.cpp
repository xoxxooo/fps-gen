// SPDX-License-Identifier: GPL-3.0-only
#include "veyra/sink/VideoEncoder.h"
#include "veyra/pipeline/EnhanceGraph.h"
#include "veyra/pipeline/GpuPassUtils.h"
#include "veyra/gfx/D3D12DeviceContext.h"
#include "veyra/gfx/CommandSlotRing.h"
#include "veyra/Log.h"

#include <windows.h>
#include <d3d12.h>

#include <algorithm>
#include <array>
#include <bit>
#include <deque>
#include <format>
#include <string>
#include <vector>

#ifdef VEYRA_HAS_AMF
#include "veyra/gfx/AmfRuntime.h"
#include "core/Context.h"
#include "core/D3D12AMF.h"
#include "core/Surface.h"
#include "components/VideoEncoderVCE.h"
#include "components/VideoEncoderHEVC.h"

namespace veyra::sink {
using namespace veyra::pipeline;

namespace {
// In-flight encoder slots. A slot is one of the encoder's own NV12 textures:
// the ring list converts the frame into it on the GPU, the AMF encoder reads
// it through the D3D12 resource fence, and the bitstream comes back from
// QueryOutput. Four in flight matches the NVENC export path.
constexpr unsigned kSlots = 4;

UINT64 fenceValue(ID3D12Fence* fence) {
    UINT64 value = 0;
    UINT size = sizeof(value);
    return SUCCEEDED(fence->GetPrivateData(AMFFenceValueGUID, &size, &value)) ? value : 0;
}
void setFenceValue(ID3D12Fence* fence, UINT64 value) {
    fence->SetPrivateData(AMFFenceValueGUID, sizeof(value), &value);
}

class AmdVcnEncoder final : public VideoEncoder {
public:
    ~AmdVcnEncoder() override { close(); }
    bool open(gfx::D3D12DeviceContext& ctx, gfx::CommandSlotRing& ring, EnhanceGraph& graph, const EncoderConfig& config, PacketWriter writer) override;
    std::vector<uint8_t> headers() const override { return extradata_; }
    bool encode(unsigned frameSlot, bool generated, int64_t pts) override;
    bool finish() override;
    void close() override;
    EncoderBackend backend() const override { return EncoderBackend::AmdVcn; }
    std::wstring lastError() const override { return error_; }
    std::wstring describe() const override {
        return hevc_ ? L"AMD VCN HEVC (AMF, zero-copy)" : L"AMD VCN H.264 (AMF, zero-copy)";
    }

private:
    bool configure(const EncoderConfig& config);
    bool fillSlot(unsigned slot, unsigned frameSlot, bool generated, ID3D12GraphicsCommandList* list);
    bool pullBitstream();

    gfx::D3D12DeviceContext* ctx_ = nullptr;
    gfx::CommandSlotRing* ring_ = nullptr;
    EnhanceGraph* graph_ = nullptr;
    PacketWriter writer_;
    ComputePass convert_;
    StateTracker states_;
    struct Slot {
        ComPtr<ID3D12Resource> nv12; // 2-plane NV12 texture (the encoder input)
        ComPtr<ID3D12Fence> fence;   // attached through AMFFenceGUID
    };
    std::array<Slot, kSlots> slots_{};
    std::deque<int64_t> ptsQueue_{}; // ordinal pts of submitted frames (no B frames: outputs come in order)
    uint32_t nextSlot_ = 0;
    amf::AMFContextPtr context_;
    amf::AMFContext2Ptr context2_;
    amf::AMFComponentPtr encoder_;
    bool hevc_ = false;
    uint32_t width_ = 0, height_ = 0;
    uint32_t fpsNum_ = 0, fpsDen_ = 1;
    uint32_t drainTimeoutMs_ = 10000;
    std::vector<uint8_t> extradata_;
    std::wstring error_;
};

bool AmdVcnEncoder::open(gfx::D3D12DeviceContext& ctx, gfx::CommandSlotRing& ring, EnhanceGraph& graph, const EncoderConfig& config, PacketWriter writer) {
    ctx_ = &ctx;
    ring_ = &ring;
    graph_ = &graph;
    writer_ = std::move(writer);
    hevc_ = config.hevc;
    width_ = graph.workWidth();
    height_ = graph.workHeight();
    fpsNum_ = std::max(1u, config.fpsNum);
    fpsDen_ = std::max(1u, config.fpsDen);
    drainTimeoutMs_ = config.drainTimeoutMs ? config.drainTimeoutMs : 10000;
    if (graph.hdrOutput()) {
        // The AMF path is 8-bit 4:2:0 for now; producing an SDR file from an
        // HDR source without telling the user would be a silent quality lie
        // (the Media Foundation path refuses for the same reason).
        error_ = L"8-bit 4:2:0 only; 10-bit HDR is not served by this path yet";
        veyra::log::error("amf-vcn", "HDR export refused: the AMF path is 8-bit only in this version");
        return false;
    }
    if (width_ < 16 || height_ < 16 || (width_ & 1) || (height_ & 1)) {
        error_ = std::format(L"Unsupported NV12 extent {}x{}", width_, height_);
        return false;
    }
    const auto& rt = gfx::amfRuntime();
    if (!rt.factory) {
        error_ = L"The AMD runtime (amfrt64.dll) is missing; update the AMD driver";
        veyra::log::error("amf-vcn", std::format("AMF runtime unavailable: {}", rt.failure ? rt.failure : "unknown"));
        return false;
    }
    AMF_RESULT result = rt.factory->CreateContext(&context_);
    context2_ = amf::AMFContext2Ptr(context_);
    if (result != AMF_OK || !context2_) {
        error_ = L"AMF context creation failed";
        veyra::log::error("amf-vcn", std::format("CreateContext failed result={}", int(result)));
        return false;
    }
    // Fails on a device of another vendor: the AMF runtime drives AMD GPUs only.
    result = context2_->InitDX12(ctx.device(), amf::AMF_DX12);
    if (result != AMF_OK) {
        error_ = L"AMF D3D12 initialisation failed (AMD GPU required)";
        veyra::log::error("amf-vcn", std::format("InitDX12 failed result={}", int(result)));
        return false;
    }
    result = rt.factory->CreateComponent(context_, hevc_ ? L"AMFVideoEncoderHW_HEVC" : L"AMFVideoEncoderVCE_AVC", &encoder_);
    if (result != AMF_OK || !encoder_) {
        error_ = L"AMF encoder component creation failed";
        veyra::log::error("amf-vcn", std::format("CreateComponent failed result={} runtime={}", int(result), rt.version));
        return false;
    }
    if (!configure(config))
        return false;
    // The same RgbToNv12 conversion the NVENC path uses (byte-identical
    // output, dither included), except the result is copied into one of the
    // encoder's own NV12 slots instead of being read back to the CPU.
    std::vector<uint8_t> shader;
    error_ = L"RgbToNv12 shader load/create failed";
    if (!convert_.loadShader("RgbToNv12.dxil", shader) ||
        !convert_.create(ctx.device(), shader, kOutputPoolSlots + 2 * kSlots, 1, 2))
        return false;
    for (unsigned i = 0; i < kOutputPoolSlots; ++i)
        makeSrv(ctx.device(), i < 2 ? graph.videoFrameResource(i) : graph.generatedFrameResource(i - 2),
                graph.outputFormat(), cpuHandleOf(convert_, i));
    for (unsigned s = 0; s < kSlots; ++s) {
        auto& slot = slots_[s];
        // One 2-plane NV12 texture: subresource 0 is the Y plane, subresource
        // 1 the UV plane; the conversion writes each through its own UAV.
        D3D12_HEAP_PROPERTIES hp{};
        hp.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width = width_;
        desc.Height = height_;
        desc.DepthOrArraySize = 1;
        desc.MipLevels = 1;
        desc.Format = DXGI_FORMAT_NV12;
        desc.SampleDesc.Count = 1;
        desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        if (FAILED(ctx.device()->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &desc,
                D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&slot.nv12)))) {
            error_ = L"NV12 slot allocation failed";
            return false;
        }
        for (unsigned plane = 0; plane < 2; ++plane) {
            D3D12_UNORDERED_ACCESS_VIEW_DESC uav{};
            uav.Format = plane ? DXGI_FORMAT_R8G8_UNORM : DXGI_FORMAT_R8_UNORM;
            uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
            uav.Texture2D.MipSlice = static_cast<UINT>(plane);
            // CreateUnorderedAccessView returns void: the descriptor heap write
            // cannot fail here (the heap was sized and created above).
            ctx.device()->CreateUnorderedAccessView(slot.nv12.Get(), nullptr, &uav,
                cpuHandleOf(convert_, kOutputPoolSlots + 2 * s + plane));
        }
        // The AMF D3D12 sync contract (the same one AMD FRC uses): AMF waits
        // on the fence attached to the resource before reading it and raises
        // it when it is done with the data.
        if (FAILED(ctx.device()->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&slot.fence)))) {
            error_ = L"fence creation failed";
            return false;
        }
        const UINT64 zero = 0;
        slot.fence->SetPrivateData(AMFFenceValueGUID, sizeof(zero), &zero);
        slot.nv12->SetPrivateDataInterface(AMFFenceGUID, slot.fence.Get());
    }
    // The SPS/PPS (VPS) the container needs, in Annex B form; the component
    // emits them at Init.
    amf::AMFInterface* extra = nullptr;
    const AMF_RESULT extraResult = hevc_ ? encoder_->GetProperty(AMF_VIDEO_ENCODER_HEVC_EXTRADATA, &extra)
                                         : encoder_->GetProperty(AMF_VIDEO_ENCODER_EXTRADATA, &extra);
    if (extraResult == AMF_OK && extra) {
        amf::AMFBufferPtr buffer(extra);
        const auto* bytes = static_cast<const uint8_t*>(buffer->GetNative());
        if (bytes && buffer->GetSize() > 0)
            extradata_.assign(bytes, bytes + buffer->GetSize());
        extra->Release();
    }
    if (extradata_.empty()) {
        error_ = L"AMF encoder returned no stream header (SPS/PPS)";
        veyra::log::error("amf-vcn", std::format("ExtraData missing result={}", int(extraResult)));
        return false;
    }
    error_.clear();
    veyra::log::info("amf-vcn", std::format("AMF VCN encoder opened {}x{} fps={}/{} runtime={} {}", hevc_ ? "HEVC" : "H.264",
        width_, height_, fpsNum_, fpsDen_, rt.version, hevc_ ? "(AMD VCN)" : "(AMD VCE)"));
    return true;
}

bool AmdVcnEncoder::configure(const EncoderConfig& config) {
    // Static properties (before Init).
    if (hevc_) {
        encoder_->SetProperty(AMF_VIDEO_ENCODER_HEVC_FRAMESIZE, AMFConstructSize(amf_int32(width_), amf_int32(height_)));
        encoder_->SetProperty(AMF_VIDEO_ENCODER_HEVC_USAGE, amf_int64(AMF_VIDEO_ENCODER_HEVC_USAGE_LOW_LATENCY));
        encoder_->SetProperty(AMF_VIDEO_ENCODER_HEVC_PROFILE, amf_int64(AMF_VIDEO_ENCODER_HEVC_PROFILE_MAIN));
        encoder_->SetProperty(AMF_VIDEO_ENCODER_HEVC_TIER, amf_int64(AMF_VIDEO_ENCODER_HEVC_TIER_MAIN));
        encoder_->SetProperty(AMF_VIDEO_ENCODER_HEVC_ASPECT_RATIO, AMFConstructRatio(1, 1));
    } else {
        encoder_->SetProperty(AMF_VIDEO_ENCODER_FRAMESIZE, AMFConstructSize(amf_int32(width_), amf_int32(height_)));
        encoder_->SetProperty(AMF_VIDEO_ENCODER_USAGE, amf_int64(AMF_VIDEO_ENCODER_USAGE_LOW_LATENCY));
        encoder_->SetProperty(AMF_VIDEO_ENCODER_PROFILE, amf_int64(AMF_VIDEO_ENCODER_PROFILE_HIGH));
        encoder_->SetProperty(AMF_VIDEO_ENCODER_ASPECT_RATIO, AMFConstructRatio(1, 1));
        // No B frames: low latency, and the outputs then come out in the
        // order the inputs were submitted (the export writer relies on it).
        encoder_->SetProperty(AMF_VIDEO_ENCODER_MAX_CONSECUTIVE_BPICTURES, amf_int64(0));
        encoder_->SetProperty(AMF_VIDEO_ENCODER_SCANTYPE, amf_int64(AMF_VIDEO_ENCODER_SCANTYPE_PROGRESSIVE));
    }
    // Rate control, mirroring the calibration of this stack: CBR and VBR
    // honour the requested bitrate; CQ is constant QP (the NVENC path uses
    // QP 20/22/22 there, so AMF gets the same).
    int64_t rateControl;
    switch (config.rateControl) {
    case ExportRateControl::Cbr:
        rateControl = hevc_ ? AMF_VIDEO_ENCODER_HEVC_RATE_CONTROL_METHOD_CBR : AMF_VIDEO_ENCODER_RATE_CONTROL_METHOD_CBR;
        break;
    case ExportRateControl::Vbr:
        rateControl = hevc_ ? AMF_VIDEO_ENCODER_HEVC_RATE_CONTROL_METHOD_PEAK_CONSTRAINED_VBR
                            : AMF_VIDEO_ENCODER_RATE_CONTROL_METHOD_PEAK_CONSTRAINED_VBR;
        break;
    case ExportRateControl::Cq:
    default:
        rateControl = hevc_ ? AMF_VIDEO_ENCODER_HEVC_RATE_CONTROL_METHOD_CONSTANT_QP
                            : AMF_VIDEO_ENCODER_RATE_CONTROL_METHOD_CONSTANT_QP;
        break;
    }
    if (hevc_) {
        encoder_->SetProperty(AMF_VIDEO_ENCODER_HEVC_RATE_CONTROL_METHOD, amf_int64(rateControl));
        if (config.rateControl == ExportRateControl::Cq)
            encoder_->SetProperty(AMF_VIDEO_ENCODER_HEVC_QVBR_QUALITY_LEVEL,
                amf_int64(std::max<int64_t>(1, std::min<int64_t>(51, config.constantQuality))));
    } else {
        encoder_->SetProperty(AMF_VIDEO_ENCODER_RATE_CONTROL_METHOD, amf_int64(rateControl));
        if (config.rateControl == ExportRateControl::Cq) {
            encoder_->SetProperty(AMF_VIDEO_ENCODER_QP_I, amf_int64(20));
            encoder_->SetProperty(AMF_VIDEO_ENCODER_QP_P, amf_int64(22));
            encoder_->SetProperty(AMF_VIDEO_ENCODER_QP_B, amf_int64(22));
        }
    }
    const uint64_t bitrate = config.bitrateKbps ? uint64_t(config.bitrateKbps) * 1000u : uint64_t(config.bitrateMbps) * 1000000u;
    if (bitrate > 0) {
        if (hevc_) {
            encoder_->SetProperty(AMF_VIDEO_ENCODER_HEVC_TARGET_BITRATE, amf_int64(bitrate));
            encoder_->SetProperty(AMF_VIDEO_ENCODER_HEVC_PEAK_BITRATE, amf_int64(bitrate));
            encoder_->SetProperty(AMF_VIDEO_ENCODER_HEVC_VBV_BUFFER_SIZE, amf_int64(bitrate / 2));
        } else {
            encoder_->SetProperty(AMF_VIDEO_ENCODER_TARGET_BITRATE, amf_int64(bitrate));
            encoder_->SetProperty(AMF_VIDEO_ENCODER_PEAK_BITRATE, amf_int64(bitrate));
            encoder_->SetProperty(AMF_VIDEO_ENCODER_VBV_BUFFER_SIZE, amf_int64(bitrate / 2));
        }
    }
    if (hevc_)
        encoder_->SetProperty(AMF_VIDEO_ENCODER_HEVC_FRAMERATE, AMFConstructRate(fpsNum_, fpsDen_));
    else
        encoder_->SetProperty(AMF_VIDEO_ENCODER_FRAMERATE, AMFConstructRate(fpsNum_, fpsDen_));
    // One keyframe every keyframeSeconds, counted in frames.
    const uint64_t gop = std::max<uint64_t>(1, (uint64_t(config.keyframeSeconds) * fpsNum_) / std::max(1u, fpsDen_));
    if (hevc_) {
        encoder_->SetProperty(AMF_VIDEO_ENCODER_HEVC_GOP_SIZE, amf_int64(gop));
        encoder_->SetProperty(AMF_VIDEO_ENCODER_HEVC_NUM_GOPS_PER_IDR, amf_int64(1));
    } else {
        encoder_->SetProperty(AMF_VIDEO_ENCODER_IDR_PERIOD, amf_int64(gop));
    }
    if (hevc_)
        encoder_->SetProperty(AMF_VIDEO_ENCODER_HEVC_QUERY_TIMEOUT, amf_int64(drainTimeoutMs_));
    else
        encoder_->SetProperty(AMF_VIDEO_ENCODER_QUERY_TIMEOUT, amf_int64(drainTimeoutMs_));
    // Low latency, on the driver's own queue.
    encoder_->SetProperty(AMF_VIDEO_ENCODER_LOWLATENCY_MODE, true);
    // The encoder's input is the NV12 slot texture.
    const AMF_RESULT result = encoder_->Init(amf::AMF_SURFACE_NV12, amf_int32(width_), amf_int32(height_));
    if (result != AMF_OK) {
        error_ = L"the driver refused the AMF encoder settings";
        veyra::log::error("amf-vcn", std::format("Init failed result={} {}x{} fps={}/{} rateControl={} bitrate={}kbits",
            int(result), width_, height_, fpsNum_, fpsDen_, int(config.rateControl), uint32_t(bitrate / 1000)));
        return false;
    }
    return true;
}

// One ring command list: wait for AMF to be done with the slot (the previous
// frame's read), run the RgbToNv12 conversion into the slot's two planes.
// The fence is raised on the queue once the list is submitted (see encode):
// a command list cannot wait on or signal a fence, only the queue can.
bool AmdVcnEncoder::fillSlot(unsigned slot, unsigned frameSlot, bool generated, ID3D12GraphicsCommandList* list) {
    auto& s = slots_[slot];
    // AMF raises this fence when it no longer reads the slot; the conversion waits for it.
    if (s.fence)
        if (const UINT64 wait = fenceValue(s.fence.Get())) ring_->queue()->Wait(s.fence.Get(), wait);
    auto* color = generated ? graph_->generatedFrameResource(frameSlot) : graph_->videoFrameResource(frameSlot);
    states_.transition(list, color, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    states_.transition(list, s.nv12.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    // The RgbToNv12 cbuffer round-trips the width/height as raw uint bytes
    // (see the NVENC/MF encoders): bit_cast, never a float conversion.
    // reserved.y carries the output dither step; ungraded exports keep the
    // exact legacy bytes because the graph reports a zero step.
    const float constants[8] = {
        std::bit_cast<float>(width_), std::bit_cast<float>(height_), 0.0f,
        std::bit_cast<float>(graph_ ? graph_->outputDitherStep() : 0.0f),
        0.0f, 0.0f, 0.0f, 0.0f,
    };
    convert_.bind(list, constants, gpuHandleOf(convert_, frameSlot + (generated ? 2u : 0u)).ptr,
                  gpuHandleOf(convert_, kOutputPoolSlots + 2 * slot).ptr);
    list->Dispatch((width_ + 15) / 16, (height_ + 15) / 16, 1);
    states_.uavBarrier(list, s.nv12.Get());
    states_.transition(list, s.nv12.Get(), D3D12_RESOURCE_STATE_COMMON);
    states_.transition(list, color, D3D12_RESOURCE_STATE_COMMON);
    return true;
}

bool AmdVcnEncoder::encode(unsigned frameSlot, bool generated, int64_t pts) {
    if (!encoder_)
        return false;
    if (frameSlot >= (generated ? kGeneratedPoolSlots : 2u)) {
        veyra::log::error("amf-vcn", std::format("frame slot out of range slot={} generated={}", frameSlot, int(generated)));
        return false;
    }
    const unsigned slot = nextSlot_;
    nextSlot_ = (slot + 1) % kSlots;
    uint32_t ringSlot = 0;
    Status status = Status::Ok;
    ID3D12GraphicsCommandList* list = ring_->acquireNext(ringSlot, status);
    if (!list) {
        error_ = L"command ring unavailable";
        veyra::log::error("amf-vcn", std::format("acquireNext failed status={}", int(status)));
        return false;
    }
    if (!fillSlot(slot, frameSlot, generated, list))
        return false;
    if (!ring_->submitAndSignal(ringSlot)) {
        error_ = L"ring submission failed";
        return false;
    }
    // The conversion is submitted: raise the slot's fence so AMF may read it
    // (AMF waits on the value recorded in AMFFenceValueGUID).
    if (auto& s = slots_[slot]; s.fence) {
        const UINT64 written = fenceValue(s.fence.Get()) + 1;
        setFenceValue(s.fence.Get(), written);
        if (FAILED(ring_->queue()->Signal(s.fence.Get(), written))) {
            error_ = L"slot fence signal failed";
            veyra::log::error("amf-vcn", "slot fence signal failed");
            return false;
        }
    }
    amf::AMFSurfacePtr surface;
    AMF_RESULT result = context2_->CreateSurfaceFromDX12Native(
        slots_[slot].nv12.Get(), &surface, nullptr);
    if (result != AMF_OK || !surface) {
        error_ = L"AMF surface creation failed";
        veyra::log::error("amf-vcn", std::format("CreateSurfaceFromDX12Native failed result={}", int(result)));
        return false;
    }
    // amf_pts is in 100 ns units, like the Media Foundation sample time.
    const amf_pts pts100ns = (amf_pts)(uint64_t(std::max<int64_t>(0, pts)) * 10000000ull * fpsDen_ / fpsNum_);
    surface->SetPts(pts100ns);
    // The encoder's queue can be full: drain one bitstream and retry once.
    // NEED_MORE_INPUT means the frame was consumed (no output yet): accepted.
    result = encoder_->SubmitInput(surface);
    if (result == AMF_INPUT_FULL && pullBitstream())
        result = encoder_->SubmitInput(surface);
    if (result != AMF_OK && result != AMF_NEED_MORE_INPUT) {
        error_ = L"AMF frame submission failed";
        veyra::log::error("amf-vcn", std::format("SubmitInput failed result={}", int(result)));
        return false;
    }
    ptsQueue_.push_back(pts);
    // Keep the bitstream backlog bounded (QueryOutput is the only readiness
    // signal: there is no poll). The export loop paces encodes at the source
    // rate, so one drain per encode keeps the GPU and the writer in step.
    if (ptsQueue_.size() >= 2 && !pullBitstream())
        return false;
    return true;
}

// Pull the bitstream of the oldest submitted frame (outputs come in order:
// no B frames) and hand it to the writer with its ordinal pts.
bool AmdVcnEncoder::pullBitstream() {
    amf::AMFDataPtr output;
    if (encoder_->QueryOutput(&output) != AMF_OK || !output) {
        error_ = std::format(L"bitstream drain timed out after {} ms", drainTimeoutMs_);
        veyra::log::error("amf-vcn", std::format("bitstream drain timed out after {} ms", drainTimeoutMs_));
        return false;
    }
    amf::AMFBufferPtr buffer(output);
    const auto* bytes = static_cast<const uint8_t*>(buffer->GetNative());
    if (!bytes || buffer->GetSize() == 0 || ptsQueue_.empty()) {
        error_ = L"AMF returned an empty bitstream";
        return false;
    }
    const int64_t pts = ptsQueue_.front();
    ptsQueue_.pop_front();
    amf_int64 pictureType = -1;
    if (hevc_)
        output->GetProperty(AMF_VIDEO_ENCODER_HEVC_OUTPUT_DATA_TYPE, &pictureType);
    else
        output->GetProperty(AMF_VIDEO_ENCODER_OUTPUT_DATA_TYPE, &pictureType);
    const bool key = pictureType == AMF_VIDEO_ENCODER_OUTPUT_DATA_TYPE_IDR ||
                     pictureType == AMF_VIDEO_ENCODER_OUTPUT_DATA_TYPE_I;
    if (!writer_ || !writer_(bytes, buffer->GetSize(), pts, key)) {
        error_ = L"the output rejected the encoded frame";
        return false;
    }
    return true;
}

bool AmdVcnEncoder::finish() {
    // End of sequence, then drain what the encoder still holds: QueryOutput
    // keeps returning the remaining bitstreams until the queue is empty.
    if (encoder_) {
        const AMF_RESULT flush = hevc_ ? encoder_->SetProperty(AMF_VIDEO_ENCODER_HEVC_END_OF_SEQUENCE, true)
                                       : encoder_->SetProperty(AMF_VIDEO_ENCODER_END_OF_SEQUENCE, true);
        if (flush != AMF_OK)
            veyra::log::warn("amf-vcn", std::format("EndOfSequence refused result={}", int(flush)));
    }
    while (!ptsQueue_.empty()) {
        if (!pullBitstream())
            return false;
    }
    return true;
}

void AmdVcnEncoder::close() {
    if (encoder_) {
        encoder_->Terminate();
        encoder_.Release();
    }
    for (auto& s : slots_) {
        s.nv12.Reset(); // the resource drops its AMFFenceGUID reference to the fence
        s.fence.Reset();
    }
    convert_ = ComputePass{};
    if (context_) {
        context_->Terminate();
        context2_.Release();
        context_.Release();
    }
    ctx_ = nullptr;
    ring_ = nullptr;
    graph_ = nullptr;
    writer_ = nullptr;
    extradata_.clear();
    ptsQueue_.clear();
}

} // namespace

std::unique_ptr<VideoEncoder> createAmdVcnEncoder() {
    return std::make_unique<AmdVcnEncoder>();
}
} // namespace veyra::sink
#endif
