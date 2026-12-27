#include "flux-render/loaders.h"

#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <map>
#include <sstream>
#include <stdexcept>

namespace flux::render {

using Microsoft::WRL::ComPtr;

namespace {

/* COM for the calling thread while an image is read or written. */
struct Wic {
    HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ComPtr<IWICImagingFactory> factory;
    Wic()
    {
        (void)CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                               IID_PPV_ARGS(factory.GetAddressOf()));
    }
    ~Wic()
    {
        factory.Reset();
        if (SUCCEEDED(com))
            CoUninitialize();
    }
};

float srgb_to_linear(float v) { return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f); }
float linear_to_srgb(float v) { return v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1 / 2.4f) - 0.055f; }

Float3 rotate_y(Float3 v, float degrees)
{
    const float a = degrees * 3.14159265f / 180.0f;
    const float c = std::cos(a), s = std::sin(a);
    return {v.x * c + v.z * s, v.y, -v.x * s + v.z * c};
}

Float3 sub(Float3 a, Float3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Float3 cross(Float3 a, Float3 b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
Float3 normalize(Float3 v)
{
    const float l = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    return l > 0 ? Float3{v.x / l, v.y / l, v.z / l} : Float3{0, 1, 0};
}

std::string rest_of_line(std::istringstream &in)
{
    std::string text;
    std::getline(in >> std::ws, text);
    while (!text.empty() && (text.back() == '\r' || text.back() == ' '))
        text.pop_back();
    return text;
}

/* "map_Bump -bm 0.5 file.png": the file name is what follows the options. */
std::string map_file(std::istringstream &in)
{
    std::string text = rest_of_line(in);
    while (!text.empty() && text.front() == '-') {
        std::istringstream words(text);
        std::string option, value;
        words >> option >> value;
        text = rest_of_line(words);
    }
    return text;
}

std::filesystem::path utf8_path(const std::string &text)
{
    return std::filesystem::path(std::u8string(text.begin(), text.end()));
}

std::map<std::string, int> load_mtl(Scene &scene, const std::filesystem::path &file)
{
    std::map<std::string, int> names;
    std::ifstream stream(file);
    std::string line;
    int current = -1;
    const auto dir = file.parent_path();
    while (std::getline(stream, line)) {
        std::istringstream in(line);
        std::string key;
        in >> key;
        if (key == "newmtl") {
            Material material;
            material.name = rest_of_line(in);
            current = static_cast<int>(scene.materials.size());
            names[material.name] = current;
            scene.materials.push_back(material);
            continue;
        }
        if (current < 0)
            continue;
        auto color = [&] {
            Float3 c;
            in >> c.x >> c.y >> c.z;
            return c;
        };
        auto map = [&](bool srgb) { return load_image(scene, dir / utf8_path(map_file(in)), srgb); };
        /* load_image grows scene.images only, so the reference stays valid. */
        Material &m = scene.materials[static_cast<std::size_t>(current)];
        if (key == "Kd")
            m.baseColor = color();
        else if (key == "Ke")
            m.emission = color();
        else if (key == "Pr")
            in >> m.roughness;
        else if (key == "Pm")
            in >> m.metallic;
        else if (key == "map_Kd")
            m.baseColorMap = map(true);
        else if (key == "map_Ke")
            m.emissionMap = map(true);
        else if (key == "map_Pr")
            m.roughnessMap = map(false);
        else if (key == "map_Pm")
            m.metallicMap = map(false);
        else if (key == "map_Bump" || key == "bump" || key == "norm")
            m.normalMap = map(false);
    }
    return names;
}

} // namespace

void build_mips(Image &image)
{
    std::array<float, 256> decode{};
    for (int i = 0; i < 256; ++i)
        decode[i] = image.srgb ? srgb_to_linear(i / 255.0f) : i / 255.0f;
    image.mips.clear();
    std::uint32_t w = image.width, h = image.height;
    while (w > 1 || h > 1) {
        const std::uint32_t nw = std::max(1u, w / 2), nh = std::max(1u, h / 2);
        const std::vector<std::uint8_t> &src = image.mips.empty() ? image.rgba : image.mips.back();
        std::vector<std::uint8_t> dst(std::size_t(nw) * nh * 4);
        for (std::uint32_t y = 0; y < nh; ++y) {
            for (std::uint32_t x = 0; x < nw; ++x) {
                const std::uint32_t x0 = std::min(x * 2, w - 1), x1 = std::min(x * 2 + 1, w - 1);
                const std::uint32_t y0 = std::min(y * 2, h - 1), y1 = std::min(y * 2 + 1, h - 1);
                const std::size_t at[4] = {(std::size_t(y0) * w + x0) * 4, (std::size_t(y0) * w + x1) * 4,
                                           (std::size_t(y1) * w + x0) * 4, (std::size_t(y1) * w + x1) * 4};
                for (int c = 0; c < 4; ++c) {
                    float sum = 0;
                    for (std::size_t o : at)
                        sum += (c < 3) ? decode[src[o + c]] : src[o + c] / 255.0f;
                    sum /= 4;
                    if (c < 3 && image.srgb)
                        sum = linear_to_srgb(sum);
                    dst[(std::size_t(y) * nw + x) * 4 + c] = static_cast<std::uint8_t>(sum * 255.0f + 0.5f);
                }
            }
        }
        image.mips.push_back(std::move(dst));
        w = nw;
        h = nh;
    }
}

int load_image(Scene &scene, const std::filesystem::path &file, bool srgb)
{
    const std::wstring key = file.lexically_normal().wstring() + (srgb ? L"|c" : L"|d");
    if (auto found = scene.imageFiles.find(key); found != scene.imageFiles.end())
        return found->second;

    std::error_code error;
    const auto written = std::filesystem::last_write_time(file, error);
    const std::wstring name = key + L'|' + std::to_wstring(error ? 0 : written.time_since_epoch().count());
    if (scene.resident.count(name)) {
        const int index = static_cast<int>(scene.images.size());
        Image known;
        known.srgb = srgb;
        known.file = name;
        scene.images.push_back(std::move(known));
        scene.imageFiles[key] = index;
        return index;
    }

    const Wic wic;
    const ComPtr<IWICImagingFactory> &factory = wic.factory;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICFormatConverter> converter;
    if (!factory ||
        FAILED(factory->CreateDecoderFromFilename(file.c_str(), nullptr, GENERIC_READ,
                                                  WICDecodeMetadataCacheOnDemand, &decoder)) ||
        FAILED(decoder->GetFrame(0, &frame)) || FAILED(factory->CreateFormatConverter(&converter)) ||
        FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone,
                                     nullptr, 0.0, WICBitmapPaletteTypeCustom)))
        return -1;
    Image image;
    image.srgb = srgb;
    image.file = name;
    if (FAILED(converter->GetSize(&image.width, &image.height)) || !image.width || !image.height)
        return -1;
    image.rgba.resize(std::size_t(image.width) * image.height * 4);
    if (FAILED(converter->CopyPixels(nullptr, image.width * 4, static_cast<UINT>(image.rgba.size()),
                                     image.rgba.data())))
        return -1;
    const int index = static_cast<int>(scene.images.size());
    build_mips(image);
    scene.images.push_back(std::move(image));
    scene.imageFiles[key] = index;
    return index;
}

void load_obj(Scene &scene, const std::filesystem::path &file, Float3 position, float yawDegrees)
{
    std::ifstream stream(file);
    if (!stream)
        throw std::runtime_error("cannot read " + file.string());

    std::vector<Float3> positions, normals;
    std::vector<Float2> uvs;
    std::map<std::string, int> materials;
    std::map<int, Mesh> meshes; /* by material */
    int material = -1;
    int fallback = -1;
    std::string line;
    while (std::getline(stream, line)) {
        std::istringstream in(line);
        std::string key;
        in >> key;
        if (key == "v") {
            Float3 p;
            in >> p.x >> p.y >> p.z;
            p = rotate_y(p, yawDegrees);
            positions.push_back({p.x + position.x, p.y + position.y, p.z + position.z});
        } else if (key == "vn") {
            Float3 n;
            in >> n.x >> n.y >> n.z;
            normals.push_back(rotate_y(n, yawDegrees));
        } else if (key == "vt") {
            Float2 t;
            in >> t.x >> t.y;
            uvs.push_back({t.x, 1.0f - t.y});
        } else if (key == "mtllib") {
            materials = load_mtl(scene, file.parent_path() / utf8_path(rest_of_line(in)));
        } else if (key == "usemtl") {
            const auto found = materials.find(rest_of_line(in));
            material = found == materials.end() ? -1 : found->second;
        } else if (key == "f") {
            struct Corner {
                Vertex vertex;
                bool hasNormal = false;
            };
            std::vector<Corner> corners;
            std::string word;
            while (in >> word) {
                long index[3] = {0, 0, 0};
                std::size_t slot = 0, start = 0;
                for (std::size_t i = 0; i <= word.size() && slot < 3; ++i) {
                    if (i == word.size() || word[i] == '/') {
                        if (i > start)
                            index[slot] = std::stol(word.substr(start, i - start));
                        ++slot;
                        start = i + 1;
                    }
                }
                auto at = [](long i, std::size_t size) {
                    const long n = i < 0 ? static_cast<long>(size) + i : i - 1;
                    return n >= 0 && n < static_cast<long>(size) ? n : -1L;
                };
                Corner corner;
                const long p = at(index[0], positions.size());
                if (p < 0)
                    continue;
                corner.vertex.position = positions[static_cast<std::size_t>(p)];
                if (const long t = at(index[1], uvs.size()); index[1] && t >= 0)
                    corner.vertex.uv = uvs[static_cast<std::size_t>(t)];
                if (const long n = at(index[2], normals.size()); index[2] && n >= 0) {
                    corner.vertex.normal = normals[static_cast<std::size_t>(n)];
                    corner.hasNormal = true;
                }
                corners.push_back(corner);
            }
            if (corners.size() < 3)
                continue;
            int used = material;
            if (used < 0) {
                if (fallback < 0) {
                    fallback = static_cast<int>(scene.materials.size());
                    scene.materials.push_back({});
                }
                used = fallback;
            }
            Mesh &mesh = meshes[used];
            mesh.material = used;
            for (std::size_t i = 1; i + 1 < corners.size(); ++i) {
                Corner triangle[3] = {corners[0], corners[i], corners[i + 1]};
                const Float3 flat = normalize(cross(sub(triangle[1].vertex.position, triangle[0].vertex.position),
                                                    sub(triangle[2].vertex.position, triangle[0].vertex.position)));
                for (Corner &corner : triangle) {
                    if (!corner.hasNormal)
                        corner.vertex.normal = flat;
                    mesh.indices.push_back(static_cast<std::uint32_t>(mesh.vertices.size()));
                    mesh.vertices.push_back(corner.vertex);
                }
            }
        }
    }
    for (auto &[id, mesh] : meshes)
        scene.meshes.push_back(std::move(mesh));
}

void add_quad(Scene &scene, Float3 o, Float3 u, Float3 v, int material, Float2 uvScale)
{
    const Float3 n = normalize(cross(u, v));
    Mesh mesh;
    mesh.material = material;
    mesh.vertices = {
        {o, n, {0, uvScale.y}},
        {{o.x + u.x, o.y + u.y, o.z + u.z}, n, {uvScale.x, uvScale.y}},
        {{o.x + u.x + v.x, o.y + u.y + v.y, o.z + u.z + v.z}, n, {uvScale.x, 0}},
        {{o.x + v.x, o.y + v.y, o.z + v.z}, n, {0, 0}},
    };
    mesh.indices = {0, 1, 2, 0, 2, 3};
    scene.meshes.push_back(std::move(mesh));
}

bool save_png(const std::filesystem::path &file, std::uint32_t width, std::uint32_t height, const std::uint8_t *rgba)
{
    const Wic wic;
    const ComPtr<IWICImagingFactory> &factory = wic.factory;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    if (!factory || FAILED(factory->CreateStream(&stream)) ||
        FAILED(stream->InitializeFromFilename(file.c_str(), GENERIC_WRITE)) ||
        FAILED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) ||
        FAILED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache)) ||
        FAILED(encoder->CreateNewFrame(&frame, nullptr)) || FAILED(frame->Initialize(nullptr)) ||
        FAILED(frame->SetSize(width, height)))
        return false;
    WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
    if (FAILED(frame->SetPixelFormat(&format)))
        return false;
    std::vector<std::uint8_t> bgra(rgba, rgba + std::size_t(width) * height * 4);
    for (std::size_t i = 0; i + 3 < bgra.size(); i += 4)
        std::swap(bgra[i], bgra[i + 2]);
    return SUCCEEDED(frame->WritePixels(height, width * 4, static_cast<UINT>(bgra.size()), bgra.data())) &&
           SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit());
}

} // namespace flux::render
