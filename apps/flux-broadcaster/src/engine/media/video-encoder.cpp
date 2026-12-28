#include "video-encoder.h"

#include "../d3d12/d3d12-context.h"
#include "../gpu-adapter-info.h"
#include "mf-encoder.h"
#include "nvenc-encoder.h"
#include "x264-encoder.h"

#include <algorithm>
#include <map>
#include <stdexcept>

namespace flux::broadcaster::media {

namespace {

bool takes(const VideoEncoderChoice &choice, const std::string &codec)
{
    return std::find(choice.codecs.begin(), choice.codecs.end(), codec) != choice.codecs.end();
}

std::uint64_t luid_value(const LUID &luid)
{
    return (std::uint64_t(std::uint32_t(luid.HighPart)) << 32) | luid.LowPart;
}

std::string mf_name(std::uint64_t gpu)
{
    for (const auto &adapter : engine::enumerate_gpu_adapters())
        if (adapter.adapter_luid == gpu) {
            if (adapter.vendor == engine::GpuVendor::Amd)
                return "AMD AMF";
            if (adapter.vendor == engine::GpuVendor::Intel)
                return "Quick Sync";
        }
    return "Media Foundation";
}

std::vector<VideoEncoderChoice> find_choices()
{
    std::vector<VideoEncoderChoice> choices, windows;
    std::map<std::string, int> names;
    const bool nvenc = NvencEncoder::available();
    for (const auto &adapter : engine::enumerate_gpu_adapters()) {
        if (adapter.software)
            continue;
        std::string name = adapter.name;
        if (const int before = names[adapter.name]++; before > 0)
            name += " #" + std::to_string(before + 1);
        if (nvenc && adapter.vendor == engine::GpuVendor::Nvidia) {
            VideoEncoderChoice choice{"nvenc", name, adapter.adapter_luid, NvencEncoder::codecs(adapter.adapter_luid)};
            if (!choice.codecs.empty())
                choices.push_back(std::move(choice));
        }
        VideoEncoderChoice choice{"mf", name, adapter.adapter_luid, MfEncoder::codecs(adapter.adapter_luid)};
        if (!choice.codecs.empty())
            windows.push_back(std::move(choice));
    }
    choices.insert(choices.end(), windows.begin(), windows.end());
    choices.push_back({"x264", "", 0, {"h264"}});
    return choices;
}

} // namespace

const std::vector<VideoEncoderChoice> &video_encoder_choices()
{
    static const std::vector<VideoEncoderChoice> choices = find_choices();
    return choices;
}

std::uint64_t video_encoder_gpu(const std::string &gpuName)
{
    if (!gpuName.empty())
        for (const VideoEncoderChoice &choice : video_encoder_choices())
            if (choice.gpuName == gpuName)
                return choice.gpu;
    return 0;
}

std::shared_ptr<VideoEncoder> create_video_encoder(engine::D3D12Context &context,
                                                   const VideoEncoderSettings &settings, PacketCallback onPacket)
{
    const std::uint64_t rendering = luid_value(context.adapterLuid());
    const auto &choices = video_encoder_choices();
    std::string id = settings.encoder.empty() ? "auto" : settings.encoder;
    std::uint64_t gpu = settings.gpu;

    /* The first choice of an encoder: on the wanted GPU, else the rendering
     * one, else any. */
    const auto find = [&](const std::string &wanted, std::uint64_t on) -> const VideoEncoderChoice * {
        for (const VideoEncoderChoice &choice : choices)
            if (choice.id == wanted && (on == 0 || choice.gpu == on) && takes(choice, settings.codec))
                return &choice;
        return nullptr;
    };

    if (id == "auto") {
        const VideoEncoderChoice *chosen = nullptr;
        const std::uint64_t first = gpu ? gpu : rendering;
        if (!(chosen = find("nvenc", first)))
            chosen = find("mf", first);
        if (!chosen && !gpu && !(chosen = find("nvenc", 0)))
            chosen = find("mf", 0);
        if (chosen) {
            id = chosen->id;
            gpu = chosen->gpu;
        } else if (!gpu && settings.codec == "h264" && settings.color == VideoColor::Sdr) {
            id = "x264";
        } else {
            throw std::runtime_error("No encoder of this computer takes this codec and colour format"
                                     + std::string(gpu ? " on the chosen graphics card." : "."));
        }
    }

    if (id == "x264")
        return std::make_shared<X264Encoder>(context, settings, std::move(onPacket));

    const VideoEncoderChoice *choice = gpu ? find(id, gpu) : find(id, rendering);
    if (!choice && !gpu)
        choice = find(id, 0);
    if (!choice)
        throw std::runtime_error(std::string(id == "nvenc" ? "NVENC" : "The graphics card's encoder")
                                 + " cannot encode this codec"
                                 + (gpu ? " on the chosen graphics card." : " on this computer."));
    const std::string where = choice->gpu == rendering ? std::string() : " · " + choice->gpuName;

    VideoEncoderSettings resolved = settings;
    if (id == "mf") {
        resolved.gpu = choice->gpu;
        return std::make_shared<MfEncoder>(context, resolved, std::move(onPacket), mf_name(choice->gpu) + where);
    }
    resolved.gpu = choice->gpu == rendering ? 0 : choice->gpu;
    auto encoder = std::make_shared<NvencEncoder>(context, resolved, std::move(onPacket));
    encoder->setName("NVENC" + where);
    return encoder;
}

} // namespace flux::broadcaster::media
