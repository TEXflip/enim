#include "load_plan.hpp"

#include <algorithm>

namespace enim {

const char* to_string(Mode mode) { return mode == Mode::Fast ? "fast" : "normal"; }

const char* to_string(FastStrategy strategy) {
    switch (strategy) {
    case FastStrategy::DirectUpload: return "DirectUpload";
    case FastStrategy::GpuConvert: return "GpuConvert";
    case FastStrategy::StreamUpload: return "StreamUpload";
    }
    return "?";
}

std::size_t gpu_convert_band_bytes(const GpuLimits& gpu) {
    return std::min(kGpuConvertStagingBytes, gpu.max_texture_buffer_size * 4); // R32UI texels
}

LoadPlan make_plan(const ImageInfo& info, const FormatCaps& caps, const GpuLimits& gpu, const Settings& settings) {
    LoadPlan plan;
    plan.display = default_display(info.layout);
    if (info.range)
        plan.display.range = {(*info.range)[0], (*info.range)[1]};

    TextureFormat tex = choose_texture_format(info.layout, plan.display);

    if (!caps.raw_mappable || settings.force_stream_upload)
        plan.fast = FastStrategy::StreamUpload;
    else if (settings.force_gpu_convert || !direct_upload_params(info.layout, info.width, tex, plan.display))
        plan.fast = FastStrategy::GpuConvert;
    else
        plan.fast = FastStrategy::DirectUpload;

    // FBO targets can't be RGB
    if (plan.fast == FastStrategy::GpuConvert)
        tex = renderable(tex);
    // the CPU converter maps the range to [0, 1], like the GPU convert pass
    else if (plan.fast == FastStrategy::StreamUpload)
        tex = unsigned_normalized(tex);

    plan.fast_bytes = info.width * info.height * tex.bytes_per_pixel() * 4 / 3; // + mip chain
    if (plan.fast == FastStrategy::GpuConvert) {
        plan.band_bytes = gpu_convert_band_bytes(gpu);
        plan.fast_bytes += std::min(plan.band_bytes, info.layout.stride * info.height);
    }

    bool fast = info.width <= gpu.max_texture_size
             && info.height <= gpu.max_texture_size
             && plan.fast_bytes <= settings.fast_mode_max_bytes;
    if (settings.force_fast_mode) fast = true;
    if (settings.force_normal_mode) fast = false;

    plan.mode = fast ? Mode::Fast : Mode::Normal;
    plan.level0 = caps.raw_mappable ? Level0Source::SourceMmap : Level0Source::DecodeToDisk;
    // normal mode frames are produced by the CPU converter (range mapped to [0, 1], so UNORM), with an alpha channel
    // so that texels not sampled yet show the previous frame
    plan.texture = fast ? tex : with_alpha(unsigned_normalized(choose_texture_format(info.layout, plan.display)));

    return plan;
}

} // namespace enim
