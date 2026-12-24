#pragma once
#include "../soft_video.h"
#include <windows.h>
#include <d3d11_4.h>
#include <wrl/client.h>
#include <cstdint>
#include <deque>
#include <string>
#include <utility>
#include <vector>

namespace absent {

using VASurfaceID = uint32_t;
constexpr VASurfaceID VA_INVALID_SURFACE = 0xFFFFFFFFu;
constexpr uint32_t VA_INVALID_ID = 0xFFFFFFFFu;
constexpr uint32_t VA_SLICE_DATA_FLAG_ALL = 0;
constexpr uint32_t VA_PICTURE_HEVC_INVALID = 1, VA_PICTURE_HEVC_LONG_TERM_REFERENCE = 2;
constexpr int VA_PICTURE_HEVC_RPS_ST_CURR_BEFORE = 16, VA_PICTURE_HEVC_RPS_ST_CURR_AFTER = 32, VA_PICTURE_HEVC_RPS_LT_CURR = 64;
enum VAProfile { VAProfileHEVCMain, VAProfileHEVCMain10 };
enum VABufferType { VAPictureParameterBufferType, VAIQMatrixBufferType };

struct VAPictureHEVC {
    VASurfaceID picture_id = VA_INVALID_SURFACE;
    int32_t pic_order_cnt = 0;
    uint32_t flags = 0;
};

struct VAPictureParameterBufferHEVC {
    VAPictureHEVC CurrPic, ReferenceFrames[15];
    uint16_t pic_width_in_luma_samples, pic_height_in_luma_samples;
    union {
        struct {
            uint32_t chroma_format_idc : 2, separate_colour_plane_flag : 1, pcm_enabled_flag : 1, scaling_list_enabled_flag : 1, transform_skip_enabled_flag : 1, amp_enabled_flag : 1,
                strong_intra_smoothing_enabled_flag : 1, sign_data_hiding_enabled_flag : 1, constrained_intra_pred_flag : 1, cu_qp_delta_enabled_flag : 1, weighted_pred_flag : 1,
                weighted_bipred_flag : 1, transquant_bypass_enabled_flag : 1, tiles_enabled_flag : 1, entropy_coding_sync_enabled_flag : 1, pps_loop_filter_across_slices_enabled_flag : 1,
                loop_filter_across_tiles_enabled_flag : 1, pcm_loop_filter_disabled_flag : 1;
        } bits;
    } pic_fields;
    uint8_t sps_max_dec_pic_buffering_minus1, bit_depth_luma_minus8, bit_depth_chroma_minus8, pcm_sample_bit_depth_luma_minus1, pcm_sample_bit_depth_chroma_minus1;
    uint8_t log2_min_luma_coding_block_size_minus3, log2_diff_max_min_luma_coding_block_size, log2_min_transform_block_size_minus2, log2_diff_max_min_transform_block_size;
    uint8_t log2_min_pcm_luma_coding_block_size_minus3, log2_diff_max_min_pcm_luma_coding_block_size, max_transform_hierarchy_depth_intra, max_transform_hierarchy_depth_inter;
    int8_t init_qp_minus26;
    uint8_t diff_cu_qp_delta_depth;
    int8_t pps_cb_qp_offset, pps_cr_qp_offset;
    uint8_t log2_parallel_merge_level_minus2, num_tile_columns_minus1, num_tile_rows_minus1;
    uint16_t column_width_minus1[19], row_height_minus1[21];
    union {
        struct {
            uint32_t lists_modification_present_flag : 1, long_term_ref_pics_present_flag : 1, sps_temporal_mvp_enabled_flag : 1, cabac_init_present_flag : 1, output_flag_present_flag : 1,
                dependent_slice_segments_enabled_flag : 1, pps_slice_chroma_qp_offsets_present_flag : 1, sample_adaptive_offset_enabled_flag : 1, deblocking_filter_override_enabled_flag : 1,
                pps_disable_deblocking_filter_flag : 1, slice_segment_header_extension_present_flag : 1, RapPicFlag : 1, IdrPicFlag : 1, IntraPicFlag : 1;
        } bits;
    } slice_parsing_fields;
    uint8_t log2_max_pic_order_cnt_lsb_minus4, num_short_term_ref_pic_sets, num_long_term_ref_pic_sps, num_ref_idx_l0_default_active_minus1, num_ref_idx_l1_default_active_minus1;
    int8_t pps_beta_offset_div2, pps_tc_offset_div2;
    uint8_t num_extra_slice_header_bits;
    uint32_t st_rps_bits;
    uint8_t reference_deltas;
    uint8_t reference_sets[3][8];
};

struct VAIQMatrixBufferHEVC {
    uint8_t ScalingList4x4[6][16], ScalingList8x8[6][64], ScalingList16x16[6][64], ScalingList32x32[2][64], ScalingListDC16x16[6], ScalingListDC32x32[2];
};

struct VASliceParameterBufferHEVC {
    uint32_t slice_data_size, slice_data_flag, slice_data_byte_offset, slice_segment_address;
    int8_t slice_qp_delta, slice_cb_qp_offset, slice_cr_qp_offset, slice_beta_offset_div2, slice_tc_offset_div2;
    uint8_t collocated_ref_idx, five_minus_max_num_merge_cand, num_ref_idx_l0_active_minus1, num_ref_idx_l1_active_minus1;
    union {
        struct {
            uint32_t LastSliceOfPic : 1, dependent_slice_segment_flag : 1, slice_type : 2, color_plane_id : 2, mvd_l1_zero_flag : 1, cabac_init_flag : 1, slice_temporal_mvp_enabled_flag : 1,
                slice_deblocking_filter_disabled_flag : 1, collocated_from_l0_flag : 1, slice_loop_filter_across_slices_enabled_flag : 1, slice_sao_luma_flag : 1, slice_sao_chroma_flag : 1;
        } fields;
    } LongSliceFlags;
    uint8_t RefPicList[2][15];
    uint8_t luma_log2_weight_denom;
    int8_t delta_chroma_log2_weight_denom, delta_luma_weight_l0[15], luma_offset_l0[15], delta_chroma_weight_l0[15][2], ChromaOffsetL0[15][2];
    int8_t delta_luma_weight_l1[15], luma_offset_l1[15], delta_chroma_weight_l1[15][2], ChromaOffsetL1[15][2];
};

bool vaDecodes(VAProfile profile);

class VaSession {
public:
    static constexpr const char* kName = "d3d11va";
    explicit VaSession(const std::function<bool(int64_t)>* wanted = nullptr) : wanted(wanted) {}
    static int pictures(int most) { return most + 3; }
    bool open(VAProfile profile, int width, int height, bool deep, int count);
    bool ready() const { return decoder != nullptr; }
    int width() const { return frameWidth; }
    int height() const { return frameHeight; }
    bool tenBit() const { return deep; }
    VASurfaceID spare(const std::vector<VASurfaceID>& busy) const;
    bool param(VABufferType type, const void* data, size_t size);
    bool slice(const void* params, size_t size, const uint8_t* data, size_t length);
    bool submit(VASurfaceID target);
    bool hand(VASurfaceID surface, int width, int height, int64_t stamp, const Color& color, const PictureSink& sink, int left = 0, int top = 0);
    bool flush(const PictureSink& sink, size_t keep = 0);
    void forget() { pending.clear(); }

private:
    template <class T> using ComPtr = Microsoft::WRL::ComPtr<T>;
    struct Pending {
        int slot;
        Picture picture;
        int left, top;
    };
    bool send();
    bool fill(D3D11_VIDEO_DECODER_BUFFER_TYPE type, const void* data, size_t size, std::vector<D3D11_VIDEO_DECODER_BUFFER_DESC>& sent);

    const std::function<bool(int64_t)>* wanted = nullptr;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID3D11VideoContext> video;
    ComPtr<ID3D11Multithread> guard;
    ComPtr<ID3D11VideoDecoder> decoder;
    ComPtr<ID3D11Texture2D> texture;
    std::vector<ComPtr<ID3D11VideoDecoderOutputView>> views;
    ComPtr<ID3D11Texture2D> ring[3];
    std::deque<Pending> pending;
    unsigned copies = 0;
    VAPictureParameterBufferHEVC pic{};
    VAIQMatrixBufferHEVC iq{};
    bool matrix = false;
    std::vector<std::pair<const uint8_t*, size_t>> slices;
    std::vector<uint8_t> stream;
    bool failed = false;
    bool deep = false;
    int frameWidth = 0;
    int frameHeight = 0;
};

std::unique_ptr<SoftDecoder> openGpuHevc(const std::vector<uint8_t>& config, std::string* error);

}
