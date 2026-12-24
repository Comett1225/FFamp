#include <initguid.h>
#include "d3d_video.h"
#include <dxgi1_2.h>
#include <dxva.h>
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <mutex>

namespace absent {

using Microsoft::WRL::ComPtr;

namespace {

GUID guidOf(bool deep) { return deep ? D3D11_DECODER_PROFILE_HEVC_VLD_MAIN10 : D3D11_DECODER_PROFILE_HEVC_VLD_MAIN; }
DXGI_FORMAT formatOf(bool deep) { return deep ? DXGI_FORMAT_P010 : DXGI_FORMAT_NV12; }

ComPtr<ID3D11Device> create(bool deep) {
    ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return nullptr;
    static const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    ComPtr<IDXGIAdapter1> adapter;
    for (UINT i = 0; factory->EnumAdapters1(i, &adapter) == S_OK; ++i) {
        DXGI_ADAPTER_DESC1 desc{};
        ComPtr<ID3D11Device> device;
        ComPtr<ID3D11VideoDevice> video;
        ComPtr<ID3D11Multithread> guard;
        BOOL decodes = FALSE;
        const GUID profile = guidOf(deep);
        if (SUCCEEDED(adapter->GetDesc1(&desc)) && !(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) &&
            SUCCEEDED(D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_VIDEO_SUPPORT, levels, UINT(std::size(levels)), D3D11_SDK_VERSION, &device, nullptr, nullptr)) &&
            SUCCEEDED(device.As(&video)) && SUCCEEDED(device.As(&guard)) && SUCCEEDED(video->CheckVideoDecoderFormat(&profile, formatOf(deep), &decodes)) && decodes) {
            guard->SetMultithreadProtected(TRUE);
            return device;
        }
        adapter.Reset();
    }
    return nullptr;
}

ComPtr<ID3D11Device> shared(bool deep) {
    static std::mutex lock;
    static auto* devices = new ComPtr<ID3D11Device>[2];
    static bool tried[2] = {};
    std::lock_guard<std::mutex> hold(lock);
    auto& device = devices[deep];
    if (device && device->GetDeviceRemovedReason() != S_OK) {
        device.Reset();
        tried[deep] = false;
    }
    if (!device && !tried[deep]) {
        tried[deep] = true;
        device = create(deep);
    }
    return device;
}

struct Locked {
    ID3D11Multithread* guard;
    explicit Locked(ID3D11Multithread* g) : guard(g) { guard->Enter(); }
    ~Locked() { guard->Leave(); }
};

void diagonal(uint8_t* out, const uint8_t* raster, int size) {
    for (int i = 0, x = 0, y = 0; i < size * size;) {
        for (; y >= 0; --y, ++x) if (x < size && y < size) out[i++] = raster[y * size + x];
        y = x;
        x = 0;
    }
}

DXVA_PicEntry_HEVC entry(const VAPictureHEVC& p) {
    DXVA_PicEntry_HEVC e;
    e.bPicEntry = 0xFF;
    if (p.picture_id == VA_INVALID_SURFACE) return e;
    e.Index7Bits = UCHAR(p.picture_id);
    e.AssociatedFlag = (p.flags & VA_PICTURE_HEVC_LONG_TERM_REFERENCE) != 0;
    return e;
}

DXVA_PicParams_HEVC picture(const VAPictureParameterBufferHEVC& v, UINT number) {
    DXVA_PicParams_HEVC p;
    memset(&p, 0, sizeof(p));
    const auto& f = v.pic_fields.bits;
    const auto& s = v.slice_parsing_fields.bits;
    const int block = 3 + v.log2_min_luma_coding_block_size_minus3;
    p.PicWidthInMinCbsY = USHORT(v.pic_width_in_luma_samples >> block);
    p.PicHeightInMinCbsY = USHORT(v.pic_height_in_luma_samples >> block);
    p.chroma_format_idc = f.chroma_format_idc;
    p.separate_colour_plane_flag = f.separate_colour_plane_flag;
    p.bit_depth_luma_minus8 = v.bit_depth_luma_minus8;
    p.bit_depth_chroma_minus8 = v.bit_depth_chroma_minus8;
    p.log2_max_pic_order_cnt_lsb_minus4 = v.log2_max_pic_order_cnt_lsb_minus4;
    p.CurrPic = entry(v.CurrPic);
    p.sps_max_dec_pic_buffering_minus1 = v.sps_max_dec_pic_buffering_minus1;
    p.log2_min_luma_coding_block_size_minus3 = v.log2_min_luma_coding_block_size_minus3;
    p.log2_diff_max_min_luma_coding_block_size = v.log2_diff_max_min_luma_coding_block_size;
    p.log2_min_transform_block_size_minus2 = v.log2_min_transform_block_size_minus2;
    p.log2_diff_max_min_transform_block_size = v.log2_diff_max_min_transform_block_size;
    p.max_transform_hierarchy_depth_inter = v.max_transform_hierarchy_depth_inter;
    p.max_transform_hierarchy_depth_intra = v.max_transform_hierarchy_depth_intra;
    p.num_short_term_ref_pic_sets = v.num_short_term_ref_pic_sets;
    p.num_long_term_ref_pics_sps = v.num_long_term_ref_pic_sps;
    p.num_ref_idx_l0_default_active_minus1 = v.num_ref_idx_l0_default_active_minus1;
    p.num_ref_idx_l1_default_active_minus1 = v.num_ref_idx_l1_default_active_minus1;
    p.init_qp_minus26 = v.init_qp_minus26;
    p.ucNumDeltaPocsOfRefRpsIdx = v.reference_deltas;
    p.wNumBitsForShortTermRPSInSlice = USHORT(v.st_rps_bits);
    p.scaling_list_enabled_flag = f.scaling_list_enabled_flag;
    p.amp_enabled_flag = f.amp_enabled_flag;
    p.sample_adaptive_offset_enabled_flag = s.sample_adaptive_offset_enabled_flag;
    p.pcm_enabled_flag = f.pcm_enabled_flag;
    if (f.pcm_enabled_flag) {
        p.pcm_sample_bit_depth_luma_minus1 = v.pcm_sample_bit_depth_luma_minus1;
        p.pcm_sample_bit_depth_chroma_minus1 = v.pcm_sample_bit_depth_chroma_minus1;
        p.log2_min_pcm_luma_coding_block_size_minus3 = v.log2_min_pcm_luma_coding_block_size_minus3;
        p.log2_diff_max_min_pcm_luma_coding_block_size = v.log2_diff_max_min_pcm_luma_coding_block_size;
        p.pcm_loop_filter_disabled_flag = f.pcm_loop_filter_disabled_flag;
    }
    p.long_term_ref_pics_present_flag = s.long_term_ref_pics_present_flag;
    p.sps_temporal_mvp_enabled_flag = s.sps_temporal_mvp_enabled_flag;
    p.strong_intra_smoothing_enabled_flag = f.strong_intra_smoothing_enabled_flag;
    p.dependent_slice_segments_enabled_flag = s.dependent_slice_segments_enabled_flag;
    p.output_flag_present_flag = s.output_flag_present_flag;
    p.num_extra_slice_header_bits = v.num_extra_slice_header_bits;
    p.sign_data_hiding_enabled_flag = f.sign_data_hiding_enabled_flag;
    p.cabac_init_present_flag = s.cabac_init_present_flag;
    p.constrained_intra_pred_flag = f.constrained_intra_pred_flag;
    p.transform_skip_enabled_flag = f.transform_skip_enabled_flag;
    p.cu_qp_delta_enabled_flag = f.cu_qp_delta_enabled_flag;
    p.pps_slice_chroma_qp_offsets_present_flag = s.pps_slice_chroma_qp_offsets_present_flag;
    p.weighted_pred_flag = f.weighted_pred_flag;
    p.weighted_bipred_flag = f.weighted_bipred_flag;
    p.transquant_bypass_enabled_flag = f.transquant_bypass_enabled_flag;
    p.tiles_enabled_flag = f.tiles_enabled_flag;
    p.entropy_coding_sync_enabled_flag = f.entropy_coding_sync_enabled_flag;
    p.loop_filter_across_tiles_enabled_flag = f.loop_filter_across_tiles_enabled_flag;
    p.pps_loop_filter_across_slices_enabled_flag = f.pps_loop_filter_across_slices_enabled_flag;
    p.deblocking_filter_override_enabled_flag = s.deblocking_filter_override_enabled_flag;
    p.pps_deblocking_filter_disabled_flag = s.pps_disable_deblocking_filter_flag;
    p.lists_modification_present_flag = s.lists_modification_present_flag;
    p.slice_segment_header_extension_present_flag = s.slice_segment_header_extension_present_flag;
    p.IrapPicFlag = s.RapPicFlag;
    p.IdrPicFlag = s.IdrPicFlag;
    p.IntraPicFlag = s.IntraPicFlag;
    p.pps_cb_qp_offset = v.pps_cb_qp_offset;
    p.pps_cr_qp_offset = v.pps_cr_qp_offset;
    if (f.tiles_enabled_flag) {
        p.num_tile_columns_minus1 = v.num_tile_columns_minus1;
        p.num_tile_rows_minus1 = v.num_tile_rows_minus1;
        for (size_t i = 0; i < std::size(p.column_width_minus1); ++i) p.column_width_minus1[i] = v.column_width_minus1[i];
        for (size_t i = 0; i < std::size(p.row_height_minus1); ++i) p.row_height_minus1[i] = v.row_height_minus1[i];
    }
    p.diff_cu_qp_delta_depth = v.diff_cu_qp_delta_depth;
    p.pps_beta_offset_div2 = v.pps_beta_offset_div2;
    p.pps_tc_offset_div2 = v.pps_tc_offset_div2;
    p.log2_parallel_merge_level_minus2 = v.log2_parallel_merge_level_minus2;
    p.CurrPicOrderCntVal = v.CurrPic.pic_order_cnt;
    for (int i = 0; i < 15; ++i) {
        p.RefPicList[i] = entry(v.ReferenceFrames[i]);
        p.PicOrderCntValList[i] = v.ReferenceFrames[i].picture_id == VA_INVALID_SURFACE ? 0 : v.ReferenceFrames[i].pic_order_cnt;
    }
    memcpy(p.RefPicSetStCurrBefore, v.reference_sets[0], 8);
    memcpy(p.RefPicSetStCurrAfter, v.reference_sets[1], 8);
    memcpy(p.RefPicSetLtCurr, v.reference_sets[2], 8);
    p.StatusReportFeedbackNumber = number;
    return p;
}

DXVA_Qmatrix_HEVC matrices(const VAIQMatrixBufferHEVC& v) {
    DXVA_Qmatrix_HEVC q;
    memset(&q, 0, sizeof(q));
    for (int i = 0; i < 6; ++i) {
        diagonal(q.ucScalingLists0[i], v.ScalingList4x4[i], 4);
        diagonal(q.ucScalingLists1[i], v.ScalingList8x8[i], 8);
        diagonal(q.ucScalingLists2[i], v.ScalingList16x16[i], 8);
        q.ucScalingListDCCoefSizeID2[i] = v.ScalingListDC16x16[i];
        if (i >= 2) continue;
        diagonal(q.ucScalingLists3[i], v.ScalingList32x32[i], 8);
        q.ucScalingListDCCoefSizeID3[i] = v.ScalingListDC32x32[i];
    }
    return q;
}

}

bool vaDecodes(VAProfile profile) { return shared(profile == VAProfileHEVCMain10) != nullptr; }

bool VaSession::open(VAProfile profile, int width, int height, bool tenBit, int count) {
    pending.clear();
    for (auto& slot : ring) slot.Reset();
    views.clear();
    decoder.Reset();
    texture.Reset();
    failed = false;
    deep = tenBit;
    device = shared(profile == VAProfileHEVCMain10);
    ComPtr<ID3D11VideoDevice> maker;
    if (!device || width < 144 || height < 144 || FAILED(device.As(&maker)) || FAILED(device.As(&guard))) return false;
    device->GetImmediateContext(&context);
    if (FAILED(context.As(&video))) return false;
    D3D11_VIDEO_DECODER_DESC desc{guidOf(deep), UINT(width), UINT(height), formatOf(deep)};
    UINT configs = 0;
    if (FAILED(maker->GetVideoDecoderConfigCount(&desc, &configs))) return false;
    D3D11_VIDEO_DECODER_CONFIG config{};
    bool found = false;
    for (UINT i = 0; i < configs && !found; ++i) found = SUCCEEDED(maker->GetVideoDecoderConfig(&desc, i, &config)) && config.ConfigBitstreamRaw == 1;
    if (!found) return false;
    D3D11_TEXTURE2D_DESC shape{};
    shape.Width = UINT(width + 127) & ~127u;
    shape.Height = UINT(height + 127) & ~127u;
    shape.MipLevels = 1;
    shape.ArraySize = UINT(count);
    shape.Format = formatOf(deep);
    shape.SampleDesc.Count = 1;
    shape.BindFlags = D3D11_BIND_DECODER;
    if (FAILED(device->CreateTexture2D(&shape, nullptr, &texture))) return false;
    views.resize(size_t(count));
    for (int i = 0; i < count; ++i) {
        D3D11_VIDEO_DECODER_OUTPUT_VIEW_DESC view{};
        view.DecodeProfile = desc.Guid;
        view.ViewDimension = D3D11_VDOV_DIMENSION_TEXTURE2D;
        view.Texture2D.ArraySlice = UINT(i);
        if (FAILED(maker->CreateVideoDecoderOutputView(texture.Get(), &view, &views[size_t(i)]))) return false;
    }
    shape.Width = UINT(width);
    shape.Height = UINT(height);
    shape.ArraySize = 1;
    shape.Usage = D3D11_USAGE_STAGING;
    shape.BindFlags = 0;
    shape.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    for (auto& slot : ring) if (FAILED(device->CreateTexture2D(&shape, nullptr, &slot))) return false;
    frameWidth = width;
    frameHeight = height;
    return SUCCEEDED(maker->CreateVideoDecoder(&desc, &config, &decoder));
}

VASurfaceID VaSession::spare(const std::vector<VASurfaceID>& busy) const {
    for (VASurfaceID id = 0; id < views.size(); ++id) if (std::find(busy.begin(), busy.end(), id) == busy.end()) return id;
    return VA_INVALID_SURFACE;
}

bool VaSession::param(VABufferType type, const void* data, size_t size) {
    if (type == VAPictureParameterBufferType && size == sizeof(pic)) {
        memcpy(&pic, data, size);
        matrix = false;
    } else if (type == VAIQMatrixBufferType && size == sizeof(iq)) {
        memcpy(&iq, data, size);
        matrix = true;
    } else {
        return false;
    }
    return true;
}

bool VaSession::slice(const void*, size_t, const uint8_t* data, size_t length) {
    slices.emplace_back(data, length);
    return true;
}

bool VaSession::fill(D3D11_VIDEO_DECODER_BUFFER_TYPE type, const void* data, size_t size, std::vector<D3D11_VIDEO_DECODER_BUFFER_DESC>& sent) {
    void* room = nullptr;
    UINT most = 0;
    if (FAILED(video->GetDecoderBuffer(decoder.Get(), type, &most, &room))) return false;
    const bool fits = room && size <= most;
    if (fits) memcpy(room, data, size);
    if (FAILED(video->ReleaseDecoderBuffer(decoder.Get(), type)) || !fits) return false;
    D3D11_VIDEO_DECODER_BUFFER_DESC desc{};
    desc.BufferType = type;
    desc.DataSize = UINT(size);
    sent.push_back(desc);
    return true;
}

bool VaSession::send() {
    stream.clear();
    std::vector<DXVA_Slice_HEVC_Short> list;
    for (const auto& [data, length] : slices) {
        DXVA_Slice_HEVC_Short s{};
        s.BSNALunitDataLocation = UINT(stream.size());
        s.SliceBytesInBuffer = UINT(length + 3);
        stream.insert(stream.end(), {0, 0, 1});
        stream.insert(stream.end(), data, data + length);
        list.push_back(s);
    }
    const size_t padding = (128 - stream.size() % 128) % 128;
    stream.resize(stream.size() + padding);
    list.back().SliceBytesInBuffer += UINT(padding);
    const DXVA_PicParams_HEVC p = picture(pic, ++copies);
    std::vector<D3D11_VIDEO_DECODER_BUFFER_DESC> sent;
    if (!fill(D3D11_VIDEO_DECODER_BUFFER_PICTURE_PARAMETERS, &p, sizeof(p), sent)) return false;
    if (matrix) {
        const DXVA_Qmatrix_HEVC q = matrices(iq);
        if (!fill(D3D11_VIDEO_DECODER_BUFFER_INVERSE_QUANTIZATION_MATRIX, &q, sizeof(q), sent)) return false;
    }
    return fill(D3D11_VIDEO_DECODER_BUFFER_BITSTREAM, stream.data(), stream.size(), sent) &&
        fill(D3D11_VIDEO_DECODER_BUFFER_SLICE_CONTROL, list.data(), list.size() * sizeof(list[0]), sent) &&
        SUCCEEDED(video->SubmitDecoderBuffers(decoder.Get(), UINT(sent.size()), sent.data()));
}

bool VaSession::submit(VASurfaceID target) {
    bool ok = !failed && !slices.empty() && target < views.size();
    if (ok) {
        HRESULT begun = E_PENDING;
        for (int attempt = 0; attempt < 100 && begun == E_PENDING; ++attempt) {
            if (attempt) Sleep(1);
            const Locked hold(guard.Get());
            begun = video->DecoderBeginFrame(decoder.Get(), views[target].Get(), 0, nullptr);
            if (FAILED(begun)) continue;
            ok = send();
            ok = SUCCEEDED(video->DecoderEndFrame(decoder.Get())) && ok;
        }
        ok = ok && SUCCEEDED(begun);
        failed = !ok;
    }
    slices.clear();
    return ok;
}

bool VaSession::flush(const PictureSink& sink, size_t keep) {
    while (pending.size() > keep) {
        Pending item = std::move(pending.front());
        pending.pop_front();
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(context->Map(ring[item.slot].Get(), 0, D3D11_MAP_READ, 0, &mapped))) {
            failed = true;
            return false;
        }
        const uint8_t* bytes = static_cast<const uint8_t*>(mapped.pData);
        const size_t unit = deep ? 2 : 1, stride = mapped.RowPitch;
        Picture& p = item.picture;
        p.plane[0] = bytes + size_t(item.top) * stride + size_t(item.left) * unit;
        p.plane[1] = bytes + stride * size_t(frameHeight) + size_t(item.top / 2) * stride + size_t(item.left & ~1) * unit;
        p.stride[0] = p.stride[1] = stride;
        sink(p);
        context->Unmap(ring[item.slot].Get(), 0);
    }
    return true;
}

bool VaSession::hand(VASurfaceID surface, int width, int height, int64_t stamp, const Color& color, const PictureSink& sink, int left, int top) {
    if (failed || left < 0 || top < 0 || left >= frameWidth || top >= frameHeight || device->GetDeviceRemovedReason() != S_OK) return false;
    Picture p;
    p.stamp = stamp;
    p.color = color;
    if (wanted && *wanted && !(*wanted)(stamp)) {
        sink(p);
        return true;
    }
    p.width = std::min(width, frameWidth - left);
    p.height = std::min(height, frameHeight - top);
    p.chromaWidth = (p.width + 1) / 2;
    p.chromaHeight = (p.height + 1) / 2;
    p.interleaved = true;
    p.bits = deep ? 10 : 8;
    p.shift = deep ? 6 : 0;
    if (!flush(sink, std::size(ring) - 1)) return false;
    int slot = 0;
    while (std::any_of(pending.begin(), pending.end(), [&](const Pending& item) { return item.slot == slot; })) ++slot;
    const D3D11_BOX part{0, 0, 0, UINT(frameWidth), UINT(frameHeight), 1};
    context->CopySubresourceRegion(ring[slot].Get(), 0, 0, 0, 0, texture.Get(), surface, &part);
    pending.push_back({slot, p, left, top});
    return true;
}

}
