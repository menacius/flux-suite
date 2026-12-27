#include "directshow-camera.h"

#include <windows.h>

#include <dshow.h>
#include <dvdmedia.h>
#include <olectl.h>
#include <wrl/client.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <string>

/* qedit.dll's sample grabber: still part of Windows, no longer in the SDK's
 * headers. */
struct __declspec(uuid("0579154A-2B53-4994-B0D0-E773148EFF85")) ISampleGrabberCB : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE SampleCB(double time, IMediaSample *sample) = 0;
    virtual HRESULT STDMETHODCALLTYPE BufferCB(double time, BYTE *buffer, long length) = 0;
};
struct __declspec(uuid("6B652FFF-11FE-4FCE-92AD-0266B5D7C78F")) ISampleGrabber : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE SetOneShot(BOOL oneShot) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetMediaType(const AM_MEDIA_TYPE *type) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetConnectedMediaType(AM_MEDIA_TYPE *type) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetBufferSamples(BOOL buffer) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetCurrentBuffer(long *size, long *buffer) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetCurrentSample(IMediaSample **sample) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetCallback(ISampleGrabberCB *callback, long method) = 0;
};

namespace flux::broadcaster::engine {

using Microsoft::WRL::ComPtr;

namespace {

constexpr CLSID kSampleGrabber = {0xC1F400A0, 0x3F08, 0x11D3, {0x9F, 0x0B, 0x00, 0x60, 0x08, 0x03, 0x9E, 0x37}};
constexpr CLSID kNullRenderer = {0xC1F400A4, 0x3F08, 0x11D3, {0x9F, 0x0B, 0x00, 0x60, 0x08, 0x03, 0x9E, 0x37}};

/* The device itself in a device interface path, in lower case: without the
 * interface class at its end, which differs between the two systems. */
std::string device_part(const std::string &link)
{
    std::string part = link.substr(0, link.find("#{"));
    std::transform(part.begin(), part.end(), part.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return part;
}

void free_type(AM_MEDIA_TYPE *type)
{
    if (!type)
        return;
    if (type->cbFormat)
        CoTaskMemFree(type->pbFormat);
    if (type->pUnk)
        type->pUnk->Release();
    CoTaskMemFree(type);
}

ComPtr<IPin> first_pin(IBaseFilter *filter, PIN_DIRECTION wanted)
{
    ComPtr<IEnumPins> pins;
    if (FAILED(filter->EnumPins(&pins)))
        return nullptr;
    ComPtr<IPin> pin;
    while (pins->Next(1, pin.ReleaseAndGetAddressOf(), nullptr) == S_OK) {
        PIN_DIRECTION direction{};
        if (SUCCEEDED(pin->QueryDirection(&direction)) && direction == wanted)
            return pin;
    }
    return nullptr;
}

ComPtr<IBaseFilter> find_device(const std::string &symbolicLink)
{
    ComPtr<ICreateDevEnum> devices;
    ComPtr<IEnumMoniker> monikers;
    if (FAILED(CoCreateInstance(CLSID_SystemDeviceEnum, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&devices))) ||
        devices->CreateClassEnumerator(CLSID_VideoInputDeviceCategory, &monikers, 0) != S_OK)
        return nullptr;
    const std::string wanted = device_part(symbolicLink);
    ComPtr<IMoniker> moniker;
    while (monikers->Next(1, moniker.ReleaseAndGetAddressOf(), nullptr) == S_OK) {
        ComPtr<IPropertyBag> bag;
        if (FAILED(moniker->BindToStorage(nullptr, nullptr, IID_PPV_ARGS(&bag))))
            continue;
        VARIANT path;
        VariantInit(&path);
        std::string link;
        if (SUCCEEDED(bag->Read(L"DevicePath", &path, nullptr)) && path.vt == VT_BSTR && path.bstrVal)
            for (const wchar_t *c = path.bstrVal; *c; ++c)
                link += *c < 128 ? char(*c) : '?';
        VariantClear(&path);
        if (link.empty() || device_part(link) != wanted)
            continue;
        ComPtr<IBaseFilter> filter;
        moniker->BindToObject(nullptr, nullptr, IID_PPV_ARGS(&filter));
        return filter;
    }
    return nullptr;
}

} // namespace

struct DirectShowCamera::Graph final : ISampleGrabberCB {
    ComPtr<IGraphBuilder> graph;
    ComPtr<ICaptureGraphBuilder2> builder;
    ComPtr<IMediaControl> control;
    ComPtr<IMediaEvent> events;
    ComPtr<ISampleGrabber> grabber;
    Handler handler;
    std::uint32_t width = 0, height = 0, pitch = 0;
    double fps = 0;
    bool broken = false;

    ~Graph()
    {
        if (control)
            control->Stop(); /* returns once the streaming thread is out of SampleCB */
        if (grabber)
            grabber->SetCallback(nullptr, 0);
    }

    /* Owned by the DirectShowCamera, which outlives the graph's use of it. */
    ULONG STDMETHODCALLTYPE AddRef() override { return 2; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void **object) override
    {
        if (!object)
            return E_POINTER;
        if (id == __uuidof(IUnknown) || id == __uuidof(ISampleGrabberCB)) {
            *object = static_cast<ISampleGrabberCB *>(this);
            return S_OK;
        }
        *object = nullptr;
        return E_NOINTERFACE;
    }
    HRESULT STDMETHODCALLTYPE BufferCB(double, BYTE *, long) override { return S_OK; }

    HRESULT STDMETHODCALLTYPE SampleCB(double, IMediaSample *sample) override
    {
        BYTE *data = nullptr;
        if (!sample || FAILED(sample->GetPointer(&data)) || !data ||
            sample->GetActualDataLength() < long(std::size_t(pitch) * height * 3 / 2))
            return S_OK;
        Frame frame;
        frame.data = data;
        frame.pitch = pitch;
        if (handler)
            handler(frame);
        return S_OK;
    }
};

DirectShowCamera::DirectShowCamera() = default;
DirectShowCamera::~DirectShowCamera() = default;

bool DirectShowCamera::supported(const std::string &symbolicLink)
{
    return device_part(symbolicLink).find("vid_0fd9&pid_007b") != std::string::npos; /* Elgato Cam Link 4K */
}

DirectShowCamera::Result DirectShowCamera::open(const std::string &symbolicLink)
{
    m_graph.reset();
    auto g = std::make_unique<Graph>();
    const ComPtr<IBaseFilter> device = find_device(symbolicLink);
    if (!device)
        return Result::Unavailable;
    ComPtr<IBaseFilter> grabberFilter, sink;
    if (FAILED(CoCreateInstance(kSampleGrabber, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&grabberFilter))) ||
        FAILED(grabberFilter.As(&g->grabber)) ||
        FAILED(CoCreateInstance(kNullRenderer, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&sink))) ||
        FAILED(CoCreateInstance(CLSID_FilterGraph, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&g->graph))) ||
        FAILED(CoCreateInstance(CLSID_CaptureGraphBuilder2, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&g->builder))) ||
        FAILED(g->graph.As(&g->control)) || FAILED(g->graph.As(&g->events)) ||
        FAILED(g->builder->SetFiltergraph(g->graph.Get())))
        return Result::Unsupported;
    if (FAILED(g->graph->AddFilter(device.Get(), L"Camera")) ||
        FAILED(g->graph->AddFilter(grabberFilter.Get(), L"Frames")) || FAILED(g->graph->AddFilter(sink.Get(), L"End")))
        return Result::Unavailable;

    ComPtr<IPin> capture;
    ComPtr<IAMStreamConfig> config;
    if (FAILED(g->builder->FindPin(device.Get(), PINDIR_OUTPUT, &PIN_CATEGORY_CAPTURE, &MEDIATYPE_Video, FALSE, 0,
                                   &capture)) ||
        FAILED(capture.As(&config)))
        return Result::Unsupported;

    AM_MEDIA_TYPE *best = nullptr;
    std::uint64_t bestScore = 0;
    int count = 0, size = 0;
    config->GetNumberOfCapabilities(&count, &size);
    if (size == int(sizeof(VIDEO_STREAM_CONFIG_CAPS))) {
        for (int i = 0; i < count; ++i) {
            AM_MEDIA_TYPE *type = nullptr;
            VIDEO_STREAM_CONFIG_CAPS caps{};
            if (FAILED(config->GetStreamCaps(i, &type, reinterpret_cast<BYTE *>(&caps))) || !type)
                continue;
            std::uint64_t score = 0;
            /* The sample grabber takes VIDEOINFOHEADER only. */
            if (type->subtype == MEDIASUBTYPE_NV12 && type->formattype == FORMAT_VideoInfo &&
                type->cbFormat >= sizeof(VIDEOINFOHEADER)) {
                const auto *info = reinterpret_cast<const VIDEOINFOHEADER *>(type->pbFormat);
                const std::uint64_t w = std::uint64_t(std::max(0L, info->bmiHeader.biWidth));
                const std::uint64_t h = std::uint64_t(std::abs(info->bmiHeader.biHeight));
                const std::uint64_t fps100 =
                    info->AvgTimePerFrame > 0 ? std::uint64_t(1'000'000'000 / info->AvgTimePerFrame) : 0;
                if (w > 0 && h > 0 && w * h <= 3840u * 2160u)
                    score = (std::uint64_t(fps100 >= 2397 ? 1 : 0) << 62) + w * h * 100000 +
                            std::min<std::uint64_t>(fps100, 99999);
            }
            if (score > bestScore) {
                free_type(best);
                best = type;
                bestScore = score;
            } else {
                free_type(type);
            }
        }
    }
    if (!best)
        return Result::Unsupported;
    const HRESULT set = config->SetFormat(best);
    if (SUCCEEDED(set)) {
        const auto *info = reinterpret_cast<const VIDEOINFOHEADER *>(best->pbFormat);
        g->pitch = std::uint32_t(info->bmiHeader.biWidth);
        g->width = g->pitch & ~1u;
        g->height = std::uint32_t(std::abs(info->bmiHeader.biHeight)) & ~1u;
        g->fps = info->AvgTimePerFrame > 0 ? 1e7 / double(info->AvgTimePerFrame) : 0.0;
        g->grabber->SetMediaType(best);
    }
    free_type(best);
    if (FAILED(set))
        return Result::Unavailable;

    g->grabber->SetOneShot(FALSE);
    g->grabber->SetBufferSamples(FALSE);
    const ComPtr<IPin> in = first_pin(grabberFilter.Get(), PINDIR_INPUT);
    const ComPtr<IPin> out = first_pin(grabberFilter.Get(), PINDIR_OUTPUT);
    const ComPtr<IPin> end = first_pin(sink.Get(), PINDIR_INPUT);
    /* Direct: no converter is put in between. */
    if (!in || !out || !end || FAILED(g->graph->ConnectDirect(capture.Get(), in.Get(), nullptr)) ||
        FAILED(g->graph->ConnectDirect(out.Get(), end.Get(), nullptr)))
        return Result::Unavailable;
    m_graph = std::move(g);
    return Result::Opened;
}

bool DirectShowCamera::start(Handler handler)
{
    if (!m_graph)
        return false;
    Graph &g = *m_graph;
    g.handler = std::move(handler);
    return SUCCEEDED(g.grabber->SetCallback(&g, 0)) && SUCCEEDED(g.control->Run());
}

void DirectShowCamera::stop() { m_graph.reset(); }

bool DirectShowCamera::lost()
{
    if (!m_graph)
        return true;
    long code = 0;
    LONG_PTR a = 0, b = 0;
    while (m_graph->events->GetEvent(&code, &a, &b, 0) == S_OK) {
        if (code == EC_DEVICE_LOST || code == EC_ERRORABORT || code == EC_STREAM_ERROR_STOPPED || code == EC_COMPLETE)
            m_graph->broken = true;
        m_graph->events->FreeEventParams(code, a, b);
    }
    return m_graph->broken;
}

std::uint32_t DirectShowCamera::width() const { return m_graph ? m_graph->width : 0; }
std::uint32_t DirectShowCamera::height() const { return m_graph ? m_graph->height : 0; }
double DirectShowCamera::fps() const { return m_graph ? m_graph->fps : 0; }

double DirectShowCamera::transferTime() const
{
    constexpr double kMeasured = 0.0333;
    return fps() > 1 ? std::min(kMeasured, 1.0 / fps()) : kMeasured;
}

bool show_camera_dialog(const std::string &symbolicLink, CameraDialog dialog, const std::wstring &title)
{
    /* Property pages are windows: an apartment of their own. */
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)))
        return false;
    bool shown = false;
    {
        ComPtr<IBaseFilter> device = find_device(symbolicLink);
        ComPtr<IUnknown> object = device;
        ComPtr<IGraphBuilder> graph;
        ComPtr<ICaptureGraphBuilder2> builder;
        if (device && dialog == CameraDialog::Crossbar) {
            /* The crossbar is a filter of its own, in front of the device. */
            ComPtr<IAMCrossbar> crossbar;
            object.Reset();
            if (SUCCEEDED(CoCreateInstance(CLSID_FilterGraph, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&graph))) &&
                SUCCEEDED(CoCreateInstance(CLSID_CaptureGraphBuilder2, nullptr, CLSCTX_INPROC_SERVER,
                                           IID_PPV_ARGS(&builder))) &&
                SUCCEEDED(builder->SetFiltergraph(graph.Get())) &&
                SUCCEEDED(graph->AddFilter(device.Get(), L"Device")) &&
                SUCCEEDED(builder->FindInterface(&LOOK_UPSTREAM_ONLY, nullptr, device.Get(), IID_IAMCrossbar,
                                                 reinterpret_cast<void **>(crossbar.GetAddressOf()))))
                crossbar.As(&object);
        }
        ComPtr<ISpecifyPropertyPages> pages;
        CAUUID ids{};
        if (object && SUCCEEDED(object.As(&pages)) && SUCCEEDED(pages->GetPages(&ids)) && ids.cElems > 0) {
            IUnknown *raw = object.Get();
            /* No owner: it would lock the program's window while it is open. */
            shown = SUCCEEDED(OleCreatePropertyFrame(nullptr, 200, 200, title.c_str(), 1, &raw, ids.cElems, ids.pElems,
                                                     LOCALE_USER_DEFAULT, 0, nullptr));
        }
        CoTaskMemFree(ids.pElems);
    }
    CoUninitialize();
    return shown;
}

} // namespace flux::broadcaster::engine
