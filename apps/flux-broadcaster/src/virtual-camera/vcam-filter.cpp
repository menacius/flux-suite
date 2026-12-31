/* The virtual camera: DirectShow capture filters (the picture, and the sound
 * that goes with it), loaded by the
 * programs that use it (Zoom, Teams, Discord, browsers). It reads the
 * pictures the Broadcaster puts in shared memory (vcam-shared.h) and gives
 * them as NV12 or YUY2, in the size the program asked for. While the
 * Broadcaster does not send, the picture is dark grey.
 *
 * Nothing of Qt or the engine is linked: it lives in other processes. */

#include "vcam-shared.h"

#include <dshow.h>
#include <dvdmedia.h>
#include <ks.h>
#include <ksmedia.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <new>
#include <string>
#include <thread>
#include <vector>

using namespace flux::broadcaster::vcam;

namespace {

HMODULE g_module = nullptr;
std::atomic<long> g_objects{0};

/* A sound buffer: 10 ms. */
constexpr std::uint32_t kAudioFrames = kAudioRate / 100;

struct Format {
    std::uint32_t width = 1920, height = 1080;
    bool yuy2 = false;
    REFERENCE_TIME interval = 333333;
    bool audio = false;
    long bytes() const
    {
        return audio ? long(kAudioFrames * 4) : long(width * height * (yuy2 ? 2 : 3) / (yuy2 ? 1 : 2));
    }
};

Format sound()
{
    Format format;
    format.audio = true;
    format.interval = 100000;
    return format;
}

DWORD setting(const wchar_t *name, DWORD fallback)
{
    DWORD value = 0, size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, name, RRF_RT_REG_DWORD, nullptr, &value, &size) != ERROR_SUCCESS)
        return fallback;
    return value;
}

/* The size the Broadcaster sends first, then the usual smaller ones; NV12
 * before YUY2. */
std::vector<Format> formats(bool audio)
{
    if (audio)
        return {sound()};
    const std::uint32_t width = std::clamp<std::uint32_t>(setting(L"width", 1920), 64, kMaxSide) & ~3u;
    const std::uint32_t height = std::clamp<std::uint32_t>(setting(L"height", 1080), 64, kMaxSide) & ~1u;
    const std::uint32_t fps = std::clamp<std::uint32_t>(setting(L"fps", 30), 1, 240);
    std::vector<std::pair<std::uint32_t, std::uint32_t>> sizes{{width, height}};
    const bool tall = height > width;
    for (const auto &[w, h] : {std::pair{1280u, 720u}, std::pair{640u, 360u}}) {
        const std::pair size = tall ? std::pair{h, w} : std::pair{w, h};
        if (size != sizes.front())
            sizes.push_back(size);
    }
    std::vector<Format> list;
    for (const bool yuy2 : {false, true})
        for (const auto &[w, h] : sizes)
            list.push_back({w, h, yuy2, REFERENCE_TIME(10000000 / fps)});
    return list;
}

/* The media subtype of a FOURCC (baseclasses' FOURCCMap). */
GUID fourcc_type(DWORD fourcc)
{
    return {fourcc, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
}

HRESULT audio_type(const Format &format, AM_MEDIA_TYPE *type)
{
    auto *wave = static_cast<WAVEFORMATEX *>(CoTaskMemAlloc(sizeof(WAVEFORMATEX)));
    if (!wave)
        return E_OUTOFMEMORY;
    *wave = {WAVE_FORMAT_PCM, 2, kAudioRate, kAudioRate * 4, 4, 16, 0};
    *type = {};
    type->majortype = MEDIATYPE_Audio;
    type->subtype = MEDIASUBTYPE_PCM;
    type->formattype = FORMAT_WaveFormatEx;
    type->bFixedSizeSamples = TRUE;
    type->lSampleSize = 4;
    type->cbFormat = sizeof(WAVEFORMATEX);
    type->pbFormat = reinterpret_cast<BYTE *>(wave);
    return format.audio ? S_OK : E_UNEXPECTED;
}

HRESULT media_type(const Format &format, AM_MEDIA_TYPE *type)
{
    if (format.audio)
        return audio_type(format, type);
    auto *info = static_cast<VIDEOINFOHEADER *>(CoTaskMemAlloc(sizeof(VIDEOINFOHEADER)));
    if (!info)
        return E_OUTOFMEMORY;
    *info = {};
    const DWORD fourcc = format.yuy2 ? MAKEFOURCC('Y', 'U', 'Y', '2') : MAKEFOURCC('N', 'V', '1', '2');
    info->rcSource = info->rcTarget = {0, 0, LONG(format.width), LONG(format.height)};
    info->AvgTimePerFrame = format.interval;
    info->dwBitRate = DWORD(std::min<std::uint64_t>(0xffffffffu,
                                                    std::uint64_t(format.bytes()) * 8 * 10000000 / format.interval));
    info->bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info->bmiHeader.biWidth = LONG(format.width);
    info->bmiHeader.biHeight = LONG(format.height);
    info->bmiHeader.biPlanes = 1;
    info->bmiHeader.biBitCount = format.yuy2 ? 16 : 12;
    info->bmiHeader.biCompression = fourcc;
    info->bmiHeader.biSizeImage = DWORD(format.bytes());

    *type = {};
    type->majortype = MEDIATYPE_Video;
    type->subtype = fourcc_type(fourcc);
    type->formattype = FORMAT_VideoInfo;
    type->bFixedSizeSamples = TRUE;
    type->lSampleSize = ULONG(format.bytes());
    type->cbFormat = sizeof(VIDEOINFOHEADER);
    type->pbFormat = reinterpret_cast<BYTE *>(info);
    return S_OK;
}

void free_type(AM_MEDIA_TYPE &type)
{
    CoTaskMemFree(type.pbFormat);
    if (type.pUnk)
        type.pUnk->Release();
    type = {};
}

/* Which of the offered formats a type is; false: none of them. */
bool match(const AM_MEDIA_TYPE *type, Format &format, bool audio)
{
    if (audio) {
        if (!type || type->majortype != MEDIATYPE_Audio || type->formattype != FORMAT_WaveFormatEx ||
            !type->pbFormat || type->cbFormat < sizeof(WAVEFORMATEX))
            return false;
        const auto *wave = reinterpret_cast<const WAVEFORMATEX *>(type->pbFormat);
        if (wave->wFormatTag != WAVE_FORMAT_PCM || wave->nChannels != 2 || wave->nSamplesPerSec != kAudioRate ||
            wave->wBitsPerSample != 16)
            return false;
        format = sound();
        return true;
    }
    if (!type || type->majortype != MEDIATYPE_Video || type->formattype != FORMAT_VideoInfo || !type->pbFormat ||
        type->cbFormat < sizeof(VIDEOINFOHEADER))
        return false;
    const auto *info = reinterpret_cast<const VIDEOINFOHEADER *>(type->pbFormat);
    for (const Format &offered : formats(false)) {
        const DWORD fourcc = offered.yuy2 ? MAKEFOURCC('Y', 'U', 'Y', '2') : MAKEFOURCC('N', 'V', '1', '2');
        if (type->subtype == fourcc_type(fourcc) && info->bmiHeader.biWidth == LONG(offered.width) &&
            std::abs(info->bmiHeader.biHeight) == LONG(offered.height)) {
            format = offered;
            if (info->AvgTimePerFrame >= 41666 && info->AvgTimePerFrame <= 10000000)
                format.interval = info->AvgTimePerFrame;
            return true;
        }
    }
    return false;
}

/* ---- The pictures ---- */

class Pictures {
public:
    ~Pictures() { close(); }

    /* The newest picture in `format`, or dark grey when there is none. */
    void fill(const Format &format, BYTE *out)
    {
        const std::uint32_t w = format.width, h = format.height;
        BYTE *nv12 = out;
        if (format.yuy2) {
            m_nv12.resize(std::size_t(w) * h * 3 / 2);
            nv12 = m_nv12.data();
        }
        if (!read(w, h, nv12)) {
            std::memset(nv12, 32, std::size_t(w) * h);
            std::memset(nv12 + std::size_t(w) * h, 128, std::size_t(w) * h / 2);
        }
        if (!format.yuy2)
            return;
        const BYTE *uv = nv12 + std::size_t(w) * h;
        for (std::uint32_t y = 0; y < h; ++y) {
            const BYTE *luma = nv12 + std::size_t(y) * w, *chroma = uv + std::size_t(y / 2) * w;
            BYTE *row = out + std::size_t(y) * w * 2;
            for (std::uint32_t x = 0; x < w; x += 2) {
                row[x * 2] = luma[x];
                row[x * 2 + 1] = chroma[x];
                row[x * 2 + 2] = luma[x + 1];
                row[x * 2 + 3] = chroma[x + 1];
            }
        }
    }

private:
    void close()
    {
        if (m_view)
            UnmapViewOfFile(m_view);
        if (m_mapping)
            CloseHandle(m_mapping);
        m_view = nullptr;
        m_mapping = nullptr;
    }

    bool open()
    {
        if (m_view)
            return true;
        m_mapping = OpenFileMappingW(FILE_MAP_READ, FALSE, kMappingName);
        if (!m_mapping)
            return false;
        m_view = static_cast<const BYTE *>(MapViewOfFile(m_mapping, FILE_MAP_READ, 0, 0, 0));
        if (!m_view)
            close();
        return m_view != nullptr;
    }

    bool read(std::uint32_t w, std::uint32_t h, BYTE *out)
    {
        if (!open())
            return false;
        const auto *header = reinterpret_cast<const Header *>(m_view);
        const std::uint64_t tick = header->tick;
        /* A Broadcaster that stopped or died: let go of its memory, so that
         * the next one makes its own. */
        if (header->magic != kMagic || tick == 0 || GetTickCount64() - tick > 2000) {
            close();
            return false;
        }
        const std::uint32_t sw = header->width, sh = header->height;
        if (sw < 64 || sh < 64 || sw > kMaxSide || sh > kMaxSide)
            return false;
        for (int attempt = 0; attempt < 3; ++attempt) {
            const std::uint64_t frames = header->frames;
            if (frames == 0)
                return false;
            const BYTE *source = m_view + kHeaderBytes + ((frames - 1) % kSlots) * std::size_t(kSlotBytes);
            MemoryBarrier();
            scale(source, sw, sh, out, w, h);
            MemoryBarrier();
            if (header->frames - frames < kSlots - 1)
                return true;
        }
        return true; /* a torn picture is better than a grey one */
    }

    /* NV12 to NV12, bilinear, whole picture kept: bars where the shapes
     * differ. */
    static void scale(const BYTE *source, std::uint32_t sw, std::uint32_t sh, BYTE *out, std::uint32_t w,
                      std::uint32_t h)
    {
        if (sw == w && sh == h) {
            std::memcpy(out, source, std::size_t(w) * h * 3 / 2);
            return;
        }
        std::uint32_t dw = w, dh = std::uint32_t(std::uint64_t(sh) * w / sw);
        if (dh > h) {
            dh = h;
            dw = std::uint32_t(std::uint64_t(sw) * h / sh);
        }
        dw = std::max(2u, dw & ~1u);
        dh = std::max(2u, dh & ~1u);
        const std::uint32_t left = ((w - dw) / 2) & ~1u, top = ((h - dh) / 2) & ~1u;
        std::memset(out, 16, std::size_t(w) * h);
        std::memset(out + std::size_t(w) * h, 128, std::size_t(w) * h / 2);
        plane(source, sw, sh, out + std::size_t(top) * w + left, dw, dh, w, 1);
        plane(source + std::size_t(sw) * sh, sw / 2, sh / 2, out + std::size_t(w) * h + std::size_t(top / 2) * w + left,
              dw / 2, dh / 2, w, 2);
    }

    static void plane(const BYTE *source, std::uint32_t sw, std::uint32_t sh, BYTE *out, std::uint32_t w,
                      std::uint32_t h, std::uint32_t pitch, std::uint32_t channels)
    {
        const std::uint32_t stepX = (sw << 16) / w, stepY = (sh << 16) / h;
        for (std::uint32_t y = 0; y < h; ++y) {
            const std::uint32_t py = y * stepY, y0 = py >> 16, y1 = std::min(y0 + 1, sh - 1), fy = (py >> 8) & 255;
            const BYTE *a = source + std::size_t(y0) * sw * channels, *b = source + std::size_t(y1) * sw * channels;
            BYTE *row = out + std::size_t(y) * pitch;
            for (std::uint32_t x = 0; x < w; ++x) {
                const std::uint32_t px = x * stepX, x0 = px >> 16, x1 = std::min(x0 + 1, sw - 1), fx = (px >> 8) & 255;
                for (std::uint32_t c = 0; c < channels; ++c) {
                    const std::uint32_t upper = a[x0 * channels + c] * (256 - fx) + a[x1 * channels + c] * fx;
                    const std::uint32_t lower = b[x0 * channels + c] * (256 - fx) + b[x1 * channels + c] * fx;
                    row[x * channels + c] = BYTE((upper * (256 - fy) + lower * fy) >> 16);
                }
            }
        }
    }

    HANDLE m_mapping = nullptr;
    const BYTE *m_view = nullptr;
    std::vector<BYTE> m_nv12;
};

/* ---- The sound ---- */

class Sound {
public:
    ~Sound() { close(); }

    /* The next 10 ms, or silence while there is nothing to give. */
    void fill(BYTE *out)
    {
        std::memset(out, 0, std::size_t(kAudioFrames) * 4);
        if (!open())
            return;
        const auto *header = reinterpret_cast<const AudioHeader *>(m_view);
        const std::uint64_t tick = header->tick;
        if (header->magic != kAudioMagic || tick == 0 || GetTickCount64() - tick > 2000) {
            close();
            return;
        }
        const std::uint64_t written = header->written;
        /* 60 ms behind: the producer writes in blocks of 21 ms. */
        constexpr std::uint64_t behind = kAudioRate * 6 / 100;
        if (written < m_at || written - m_at > kAudioRate / 5)
            m_at = written > behind ? written - behind : 0;
        if (written - m_at < kAudioFrames)
            return;
        MemoryBarrier();
        const BYTE *ring = m_view + kHeaderBytes;
        for (std::uint32_t i = 0; i < kAudioFrames; ++i)
            std::memcpy(out + std::size_t(i) * 4, ring + std::size_t((m_at + i) % kRingFrames) * 4, 4);
        m_at += kAudioFrames;
    }

private:
    void close()
    {
        if (m_view)
            UnmapViewOfFile(m_view);
        if (m_mapping)
            CloseHandle(m_mapping);
        m_view = nullptr;
        m_mapping = nullptr;
        m_at = 0;
    }

    bool open()
    {
        if (m_view)
            return true;
        m_mapping = OpenFileMappingW(FILE_MAP_READ, FALSE, kAudioMappingName);
        if (!m_mapping)
            return false;
        m_view = static_cast<const BYTE *>(MapViewOfFile(m_mapping, FILE_MAP_READ, 0, 0, 0));
        if (!m_view)
            close();
        return m_view != nullptr;
    }

    HANDLE m_mapping = nullptr;
    const BYTE *m_view = nullptr;
    std::uint64_t m_at = 0;
};

/* ---- A filter and its one output pin ---- */

class Filter;

class Pin final : public IPin, public IAMStreamConfig, public IKsPropertySet, public IQualityControl {
public:
    explicit Pin(Filter &filter) : m_filter(filter) {}
    ~Pin() { disconnect(); }

    STDMETHODIMP QueryInterface(REFIID iid, void **out) override;
    STDMETHODIMP_(ULONG) AddRef() override;
    STDMETHODIMP_(ULONG) Release() override;

    /* IPin */
    STDMETHODIMP Connect(IPin *receiver, const AM_MEDIA_TYPE *asked) override;
    STDMETHODIMP ReceiveConnection(IPin *, const AM_MEDIA_TYPE *) override { return E_UNEXPECTED; }
    STDMETHODIMP Disconnect() override;
    STDMETHODIMP ConnectedTo(IPin **pin) override;
    STDMETHODIMP ConnectionMediaType(AM_MEDIA_TYPE *type) override;
    STDMETHODIMP QueryPinInfo(PIN_INFO *info) override;
    STDMETHODIMP QueryDirection(PIN_DIRECTION *direction) override
    {
        *direction = PINDIR_OUTPUT;
        return S_OK;
    }
    STDMETHODIMP QueryId(LPWSTR *id) override;
    STDMETHODIMP QueryAccept(const AM_MEDIA_TYPE *type) override
    {
        Format format;
        return match(type, format, audio()) ? S_OK : S_FALSE;
    }
    STDMETHODIMP EnumMediaTypes(IEnumMediaTypes **types) override;
    STDMETHODIMP QueryInternalConnections(IPin **, ULONG *) override { return E_NOTIMPL; }
    STDMETHODIMP EndOfStream() override { return E_UNEXPECTED; }
    STDMETHODIMP BeginFlush() override { return E_UNEXPECTED; }
    STDMETHODIMP EndFlush() override { return E_UNEXPECTED; }
    STDMETHODIMP NewSegment(REFERENCE_TIME, REFERENCE_TIME, double) override { return S_OK; }

    /* IAMStreamConfig */
    STDMETHODIMP SetFormat(AM_MEDIA_TYPE *type) override;
    STDMETHODIMP GetFormat(AM_MEDIA_TYPE **type) override;
    STDMETHODIMP GetNumberOfCapabilities(int *count, int *size) override;
    STDMETHODIMP GetStreamCaps(int index, AM_MEDIA_TYPE **type, BYTE *caps) override;

    /* IKsPropertySet: a capture pin says it is one. */
    STDMETHODIMP Set(REFGUID, DWORD, LPVOID, DWORD, LPVOID, DWORD) override { return E_NOTIMPL; }
    STDMETHODIMP Get(REFGUID set, DWORD property, LPVOID, DWORD, LPVOID data, DWORD size, DWORD *returned) override
    {
        if (set != AMPROPSETID_Pin)
            return E_PROP_SET_UNSUPPORTED;
        if (property != AMPROPERTY_PIN_CATEGORY)
            return E_PROP_ID_UNSUPPORTED;
        if (returned)
            *returned = sizeof(GUID);
        if (!data)
            return returned ? S_OK : E_POINTER;
        if (size < sizeof(GUID))
            return E_UNEXPECTED;
        *static_cast<GUID *>(data) = PIN_CATEGORY_CAPTURE;
        return S_OK;
    }
    STDMETHODIMP QuerySupported(REFGUID set, DWORD property, DWORD *support) override
    {
        if (set != AMPROPSETID_Pin)
            return E_PROP_SET_UNSUPPORTED;
        if (property != AMPROPERTY_PIN_CATEGORY)
            return E_PROP_ID_UNSUPPORTED;
        if (support)
            *support = KSPROPERTY_SUPPORT_GET;
        return S_OK;
    }

    STDMETHODIMP Notify(IBaseFilter *, Quality) override { return S_OK; }
    STDMETHODIMP SetSink(IQualityControl *) override { return S_OK; }

    void start(IReferenceClock *clock);
    void run(REFERENCE_TIME start) { m_start = start; m_running = true; }
    void pause() { m_running = false; }
    void stop();
    void disconnect();
    bool connected() const { return m_peer != nullptr; }

private:
    bool audio() const;
    Format current() const { return m_chosen ? m_format : formats(audio()).front(); }
    void stream();

    Filter &m_filter;
    IPin *m_peer = nullptr;
    IMemInputPin *m_input = nullptr;
    IMemAllocator *m_allocator = nullptr;
    Format m_connected;
    Format m_format; /* SetFormat's */
    bool m_chosen = false;

    std::thread m_thread;
    std::atomic<bool> m_stopping{false};
    std::atomic<bool> m_running{false};
    std::atomic<REFERENCE_TIME> m_start{0};
    IReferenceClock *m_clock = nullptr;
    Pictures m_pictures;
    Sound m_sound;
};

class Filter final : public IBaseFilter, public IAMFilterMiscFlags {
public:
    explicit Filter(bool audio) : m_audio(audio), m_pin(*this) { ++g_objects; }
    bool audio() const { return m_audio; }
    ~Filter()
    {
        m_pin.stop();
        if (m_clock)
            m_clock->Release();
        --g_objects;
    }

    STDMETHODIMP QueryInterface(REFIID iid, void **out) override
    {
        if (iid == IID_IUnknown || iid == IID_IPersist || iid == IID_IMediaFilter || iid == IID_IBaseFilter)
            *out = static_cast<IBaseFilter *>(this);
        else if (iid == IID_IAMFilterMiscFlags)
            *out = static_cast<IAMFilterMiscFlags *>(this);
        else if (iid == IID_IAMStreamConfig)
            *out = static_cast<IAMStreamConfig *>(&m_pin);
        else {
            *out = nullptr;
            return E_NOINTERFACE;
        }
        static_cast<IUnknown *>(*out)->AddRef();
        return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return ULONG(++m_refs); }
    STDMETHODIMP_(ULONG) Release() override
    {
        const long refs = --m_refs;
        if (refs == 0)
            delete this;
        return ULONG(refs);
    }

    STDMETHODIMP GetClassID(CLSID *id) override
    {
        *id = m_audio ? kAudioFilterClass : kFilterClass;
        return S_OK;
    }
    STDMETHODIMP Stop() override
    {
        std::lock_guard lock(m_mutex);
        m_pin.stop();
        m_state = State_Stopped;
        return S_OK;
    }
    STDMETHODIMP Pause() override
    {
        std::lock_guard lock(m_mutex);
        if (m_state == State_Stopped)
            m_pin.start(m_clock);
        else
            m_pin.pause();
        m_state = State_Paused;
        return S_OK;
    }
    STDMETHODIMP Run(REFERENCE_TIME start) override
    {
        std::lock_guard lock(m_mutex);
        if (m_state == State_Stopped)
            m_pin.start(m_clock);
        m_pin.run(start);
        m_state = State_Running;
        return S_OK;
    }
    STDMETHODIMP GetState(DWORD, FILTER_STATE *state) override
    {
        *state = m_state;
        /* A live source has nothing to give while paused. */
        return m_state == State_Paused ? VFW_S_CANT_CUE : S_OK;
    }
    STDMETHODIMP SetSyncSource(IReferenceClock *clock) override
    {
        std::lock_guard lock(m_mutex);
        if (clock)
            clock->AddRef();
        if (m_clock)
            m_clock->Release();
        m_clock = clock;
        return S_OK;
    }
    STDMETHODIMP GetSyncSource(IReferenceClock **clock) override
    {
        std::lock_guard lock(m_mutex);
        if (m_clock)
            m_clock->AddRef();
        *clock = m_clock;
        return S_OK;
    }
    STDMETHODIMP EnumPins(IEnumPins **pins) override;
    STDMETHODIMP FindPin(LPCWSTR id, IPin **pin) override
    {
        if (wcscmp(id, L"Capture") != 0) {
            *pin = nullptr;
            return VFW_E_NOT_FOUND;
        }
        m_pin.AddRef();
        *pin = &m_pin;
        return S_OK;
    }
    STDMETHODIMP QueryFilterInfo(FILTER_INFO *info) override
    {
        std::lock_guard lock(m_mutex);
        wcscpy_s(info->achName, m_name.c_str());
        info->pGraph = m_graph;
        if (m_graph)
            m_graph->AddRef();
        return S_OK;
    }
    STDMETHODIMP JoinFilterGraph(IFilterGraph *graph, LPCWSTR name) override
    {
        std::lock_guard lock(m_mutex);
        m_graph = graph; /* not counted, as DirectShow asks */
        m_name = name ? name : L"";
        if (m_name.size() >= MAX_FILTER_NAME)
            m_name.resize(MAX_FILTER_NAME - 1);
        return S_OK;
    }
    STDMETHODIMP QueryVendorInfo(LPWSTR *) override { return E_NOTIMPL; }
    STDMETHODIMP_(ULONG) GetMiscFlags() override { return AM_FILTER_MISC_FLAGS_IS_SOURCE; }

    Pin &pin() { return m_pin; }
    FILTER_STATE state() const { return m_state; }

private:
    std::atomic<long> m_refs{1};
    std::mutex m_mutex;
    const bool m_audio;
    Pin m_pin;
    std::atomic<FILTER_STATE> m_state{State_Stopped};
    IReferenceClock *m_clock = nullptr;
    IFilterGraph *m_graph = nullptr;
    std::wstring m_name;
};

/* ---- Enumerators ---- */

class PinEnum final : public IEnumPins {
public:
    PinEnum(Filter &filter, ULONG at) : m_filter(filter), m_at(at) { m_filter.AddRef(); }
    ~PinEnum() { m_filter.Release(); }
    STDMETHODIMP QueryInterface(REFIID iid, void **out) override
    {
        if (iid != IID_IUnknown && iid != IID_IEnumPins) {
            *out = nullptr;
            return E_NOINTERFACE;
        }
        *out = this;
        AddRef();
        return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return ULONG(++m_refs); }
    STDMETHODIMP_(ULONG) Release() override
    {
        const long refs = --m_refs;
        if (refs == 0)
            delete this;
        return ULONG(refs);
    }
    STDMETHODIMP Next(ULONG count, IPin **pins, ULONG *fetched) override
    {
        ULONG got = 0;
        if (m_at == 0 && count > 0) {
            m_filter.pin().AddRef();
            pins[got++] = &m_filter.pin();
            m_at = 1;
        }
        if (fetched)
            *fetched = got;
        return got == count ? S_OK : S_FALSE;
    }
    STDMETHODIMP Skip(ULONG count) override
    {
        m_at += count;
        return m_at <= 1 ? S_OK : S_FALSE;
    }
    STDMETHODIMP Reset() override
    {
        m_at = 0;
        return S_OK;
    }
    STDMETHODIMP Clone(IEnumPins **clone) override
    {
        *clone = new (std::nothrow) PinEnum(m_filter, m_at);
        return *clone ? S_OK : E_OUTOFMEMORY;
    }

private:
    std::atomic<long> m_refs{1};
    Filter &m_filter;
    ULONG m_at;
};

class TypeEnum final : public IEnumMediaTypes {
public:
    TypeEnum(std::vector<Format> list, ULONG at) : m_list(std::move(list)), m_at(at) { ++g_objects; }
    ~TypeEnum() { --g_objects; }
    STDMETHODIMP QueryInterface(REFIID iid, void **out) override
    {
        if (iid != IID_IUnknown && iid != IID_IEnumMediaTypes) {
            *out = nullptr;
            return E_NOINTERFACE;
        }
        *out = this;
        AddRef();
        return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return ULONG(++m_refs); }
    STDMETHODIMP_(ULONG) Release() override
    {
        const long refs = --m_refs;
        if (refs == 0)
            delete this;
        return ULONG(refs);
    }
    STDMETHODIMP Next(ULONG count, AM_MEDIA_TYPE **types, ULONG *fetched) override
    {
        ULONG got = 0;
        while (got < count && m_at < m_list.size()) {
            auto *type = static_cast<AM_MEDIA_TYPE *>(CoTaskMemAlloc(sizeof(AM_MEDIA_TYPE)));
            if (!type || FAILED(media_type(m_list[m_at], type))) {
                CoTaskMemFree(type);
                break;
            }
            types[got++] = type;
            ++m_at;
        }
        if (fetched)
            *fetched = got;
        return got == count ? S_OK : S_FALSE;
    }
    STDMETHODIMP Skip(ULONG count) override
    {
        m_at += count;
        return m_at <= m_list.size() ? S_OK : S_FALSE;
    }
    STDMETHODIMP Reset() override
    {
        m_at = 0;
        return S_OK;
    }
    STDMETHODIMP Clone(IEnumMediaTypes **clone) override
    {
        *clone = new (std::nothrow) TypeEnum(m_list, m_at);
        return *clone ? S_OK : E_OUTOFMEMORY;
    }

private:
    std::atomic<long> m_refs{1};
    std::vector<Format> m_list;
    ULONG m_at;
};

STDMETHODIMP Filter::EnumPins(IEnumPins **pins)
{
    *pins = new (std::nothrow) PinEnum(*this, 0);
    return *pins ? S_OK : E_OUTOFMEMORY;
}

/* ---- Pin ---- */

bool Pin::audio() const
{
    return m_filter.audio();
}

STDMETHODIMP Pin::QueryInterface(REFIID iid, void **out)
{
    if (iid == IID_IUnknown || iid == IID_IPin)
        *out = static_cast<IPin *>(this);
    else if (iid == IID_IAMStreamConfig)
        *out = static_cast<IAMStreamConfig *>(this);
    else if (iid == IID_IKsPropertySet)
        *out = static_cast<IKsPropertySet *>(this);
    else if (iid == IID_IQualityControl)
        *out = static_cast<IQualityControl *>(this);
    else {
        *out = nullptr;
        return E_NOINTERFACE;
    }
    AddRef();
    return S_OK;
}

/* The pin lives as long as its filter. */
STDMETHODIMP_(ULONG) Pin::AddRef() { return m_filter.AddRef(); }
STDMETHODIMP_(ULONG) Pin::Release() { return m_filter.Release(); }

STDMETHODIMP Pin::Connect(IPin *receiver, const AM_MEDIA_TYPE *asked)
{
    if (!receiver)
        return E_POINTER;
    if (m_peer)
        return VFW_E_ALREADY_CONNECTED;
    if (m_filter.state() != State_Stopped)
        return VFW_E_NOT_STOPPED;

    std::vector<Format> candidates = formats(audio());
    if (m_chosen)
        candidates.insert(candidates.begin(), m_format);
    Format wanted;
    const bool specific = asked && match(asked, wanted, audio());
    if (specific)
        candidates = {wanted};

    IMemInputPin *input = nullptr;
    if (FAILED(receiver->QueryInterface(IID_IMemInputPin, reinterpret_cast<void **>(&input))))
        return VFW_E_TYPE_NOT_ACCEPTED;
    for (const Format &format : candidates) {
        AM_MEDIA_TYPE type;
        if (FAILED(media_type(format, &type)))
            continue;
        /* A partial type (only "video", or only a subtype) is a filter. */
        const bool fits = specific || !asked ||
                          ((asked->majortype == GUID_NULL || asked->majortype == type.majortype) &&
                           (asked->subtype == GUID_NULL || asked->subtype == type.subtype) &&
                           asked->formattype == GUID_NULL);
        if (!fits || FAILED(receiver->ReceiveConnection(this, &type))) {
            free_type(type);
            continue;
        }
        free_type(type);

        ALLOCATOR_PROPERTIES wantedBuffers{}, actual{};
        input->GetAllocatorRequirements(&wantedBuffers);
        wantedBuffers.cBuffers = std::max(wantedBuffers.cBuffers, format.audio ? 8L : 4L);
        wantedBuffers.cbBuffer = std::max(wantedBuffers.cbBuffer, format.bytes());
        wantedBuffers.cbAlign = std::max(wantedBuffers.cbAlign, 1L);
        IMemAllocator *allocator = nullptr;
        HRESULT result = input->GetAllocator(&allocator);
        if (FAILED(result))
            result = CoCreateInstance(CLSID_MemoryAllocator, nullptr, CLSCTX_INPROC_SERVER, IID_IMemAllocator,
                                      reinterpret_cast<void **>(&allocator));
        if (SUCCEEDED(result))
            result = allocator->SetProperties(&wantedBuffers, &actual);
        if (SUCCEEDED(result) && actual.cbBuffer < format.bytes())
            result = E_FAIL;
        if (SUCCEEDED(result))
            result = input->NotifyAllocator(allocator, FALSE);
        if (FAILED(result)) {
            if (allocator)
                allocator->Release();
            receiver->Disconnect();
            continue;
        }
        receiver->AddRef();
        m_peer = receiver;
        m_input = input;
        m_allocator = allocator;
        m_connected = format;
        return S_OK;
    }
    input->Release();
    return VFW_E_NO_ACCEPTABLE_TYPES;
}

void Pin::disconnect()
{
    if (m_allocator)
        m_allocator->Release();
    if (m_input)
        m_input->Release();
    if (m_peer)
        m_peer->Release();
    m_allocator = nullptr;
    m_input = nullptr;
    m_peer = nullptr;
}

STDMETHODIMP Pin::Disconnect()
{
    if (m_filter.state() != State_Stopped)
        return VFW_E_NOT_STOPPED;
    if (!m_peer)
        return S_FALSE;
    disconnect();
    return S_OK;
}

STDMETHODIMP Pin::ConnectedTo(IPin **pin)
{
    if (!m_peer) {
        *pin = nullptr;
        return VFW_E_NOT_CONNECTED;
    }
    m_peer->AddRef();
    *pin = m_peer;
    return S_OK;
}

STDMETHODIMP Pin::ConnectionMediaType(AM_MEDIA_TYPE *type)
{
    if (!m_peer) {
        *type = {};
        return VFW_E_NOT_CONNECTED;
    }
    return media_type(m_connected, type);
}

STDMETHODIMP Pin::QueryPinInfo(PIN_INFO *info)
{
    info->pFilter = &m_filter;
    m_filter.AddRef();
    info->dir = PINDIR_OUTPUT;
    wcscpy_s(info->achName, L"Capture");
    return S_OK;
}

STDMETHODIMP Pin::QueryId(LPWSTR *id)
{
    *id = static_cast<LPWSTR>(CoTaskMemAlloc(sizeof(L"Capture")));
    if (!*id)
        return E_OUTOFMEMORY;
    std::memcpy(*id, L"Capture", sizeof(L"Capture"));
    return S_OK;
}

STDMETHODIMP Pin::EnumMediaTypes(IEnumMediaTypes **types)
{
    std::vector<Format> list = formats(audio());
    if (m_chosen)
        list.insert(list.begin(), m_format);
    *types = new (std::nothrow) TypeEnum(std::move(list), 0);
    return *types ? S_OK : E_OUTOFMEMORY;
}

STDMETHODIMP Pin::SetFormat(AM_MEDIA_TYPE *type)
{
    if (m_filter.state() != State_Stopped)
        return VFW_E_NOT_STOPPED;
    if (!type) {
        m_chosen = false;
        return S_OK;
    }
    Format format;
    if (!match(type, format, audio()))
        return VFW_E_INVALIDMEDIATYPE;
    m_format = format;
    m_chosen = true;
    return S_OK;
}

STDMETHODIMP Pin::GetFormat(AM_MEDIA_TYPE **type)
{
    *type = static_cast<AM_MEDIA_TYPE *>(CoTaskMemAlloc(sizeof(AM_MEDIA_TYPE)));
    if (!*type)
        return E_OUTOFMEMORY;
    return media_type(m_peer ? m_connected : current(), *type);
}

STDMETHODIMP Pin::GetNumberOfCapabilities(int *count, int *size)
{
    *count = int(formats(audio()).size());
    *size = audio() ? sizeof(AUDIO_STREAM_CONFIG_CAPS) : sizeof(VIDEO_STREAM_CONFIG_CAPS);
    return S_OK;
}

STDMETHODIMP Pin::GetStreamCaps(int index, AM_MEDIA_TYPE **type, BYTE *caps)
{
    const std::vector<Format> list = formats(audio());
    if (index < 0)
        return E_INVALIDARG;
    if (index >= int(list.size()))
        return S_FALSE;
    const Format &format = list[std::size_t(index)];
    *type = static_cast<AM_MEDIA_TYPE *>(CoTaskMemAlloc(sizeof(AM_MEDIA_TYPE)));
    if (!*type)
        return E_OUTOFMEMORY;
    const HRESULT result = media_type(format, *type);
    if (FAILED(result))
        return result;
    if (format.audio) {
        auto *c = reinterpret_cast<AUDIO_STREAM_CONFIG_CAPS *>(caps);
        *c = {};
        c->guid = MEDIATYPE_Audio;
        c->MinimumChannels = c->MaximumChannels = 2;
        c->MinimumBitsPerSample = c->MaximumBitsPerSample = 16;
        c->MinimumSampleFrequency = c->MaximumSampleFrequency = kAudioRate;
        return S_OK;
    }
    auto *c = reinterpret_cast<VIDEO_STREAM_CONFIG_CAPS *>(caps);
    *c = {};
    c->guid = FORMAT_VideoInfo;
    const SIZE size{LONG(format.width), LONG(format.height)};
    c->InputSize = c->MinCroppingSize = c->MaxCroppingSize = c->MinOutputSize = c->MaxOutputSize = size;
    c->MinFrameInterval = format.interval;
    c->MaxFrameInterval = 10000000;
    c->MinBitsPerSecond = 1;
    c->MaxBitsPerSecond = LONG_MAX;
    return S_OK;
}

void Pin::start(IReferenceClock *clock)
{
    if (!m_peer || m_thread.joinable())
        return;
    if (FAILED(m_allocator->Commit()))
        return;
    m_clock = clock;
    if (m_clock)
        m_clock->AddRef();
    m_stopping = false;
    m_thread = std::thread([this] { stream(); });
}

void Pin::stop()
{
    m_stopping = true;
    m_running = false;
    if (m_allocator)
        m_allocator->Decommit(); /* lets GetBuffer return */
    if (m_thread.joinable())
        m_thread.join();
    if (m_clock)
        m_clock->Release();
    m_clock = nullptr;
}

void Pin::stream()
{
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    LARGE_INTEGER frequency, now;
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&now);
    const Format format = m_connected;
    const std::int64_t step = frequency.QuadPart * format.interval / 10000000;
    std::int64_t due = now.QuadPart;
    REFERENCE_TIME last = -1;

    while (!m_stopping) {
        QueryPerformanceCounter(&now);
        if (due > now.QuadPart) {
            LARGE_INTEGER wait;
            wait.QuadPart = -((due - now.QuadPart) * 10000000 / frequency.QuadPart);
            if (timer && SetWaitableTimer(timer, &wait, 0, nullptr, nullptr, FALSE))
                WaitForSingleObject(timer, 1000);
            else
                Sleep(DWORD(-wait.QuadPart / 10000));
        }
        due += step;
        QueryPerformanceCounter(&now);
        if (now.QuadPart - due > 4 * step)
            due = now.QuadPart; /* fell behind: no burst */
        if (!m_running || m_stopping)
            continue;

        IMediaSample *sample = nullptr;
        if (FAILED(m_allocator->GetBuffer(&sample, nullptr, nullptr, 0))) {
            Sleep(5);
            continue;
        }
        BYTE *data = nullptr;
        if (SUCCEEDED(sample->GetPointer(&data)) && sample->GetSize() >= format.bytes()) {
            if (format.audio)
                m_sound.fill(data);
            else
                m_pictures.fill(format, data);
            sample->SetActualDataLength(format.bytes());
            REFERENCE_TIME time = last < 0 ? 0 : last + format.interval;
            REFERENCE_TIME clock = 0;
            if (m_clock && SUCCEEDED(m_clock->GetTime(&clock)))
                time = std::max(time, clock - m_start.load());
            last = time;
            REFERENCE_TIME end = time + format.interval;
            sample->SetTime(&time, &end);
            sample->SetSyncPoint(TRUE);
            m_input->Receive(sample);
        }
        sample->Release();
    }
    if (timer)
        CloseHandle(timer);
    CoUninitialize();
}

/* ---- COM ---- */

class Factory final : public IClassFactory {
public:
    explicit Factory(bool audio) : m_audio(audio) {}
    STDMETHODIMP QueryInterface(REFIID iid, void **out) override
    {
        if (iid != IID_IUnknown && iid != IID_IClassFactory) {
            *out = nullptr;
            return E_NOINTERFACE;
        }
        *out = this;
        return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return 2; } /* static */
    STDMETHODIMP_(ULONG) Release() override { return 1; }
    STDMETHODIMP CreateInstance(IUnknown *outer, REFIID iid, void **out) override
    {
        *out = nullptr;
        if (outer)
            return CLASS_E_NOAGGREGATION;
        auto *filter = new (std::nothrow) Filter(m_audio);
        if (!filter)
            return E_OUTOFMEMORY;
        const HRESULT result = filter->QueryInterface(iid, out);
        filter->Release();
        return result;
    }
    STDMETHODIMP LockServer(BOOL lock) override
    {
        g_objects += lock ? 1 : -1;
        return S_OK;
    }

private:
    const bool m_audio;
};

Factory g_factory{false}, g_audioFactory{true};

} // namespace

STDAPI DllGetClassObject(REFCLSID id, REFIID iid, void **out)
{
    if (id != kFilterClass && id != kAudioFilterClass) {
        *out = nullptr;
        return CLASS_E_CLASSNOTAVAILABLE;
    }
    return (id == kAudioFilterClass ? g_audioFactory : g_factory).QueryInterface(iid, out);
}

STDAPI DllCanUnloadNow()
{
    return g_objects == 0 ? S_OK : S_FALSE;
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, void *)
{
    if (reason == DLL_PROCESS_ATTACH)
        g_module = instance;
    return TRUE;
}
