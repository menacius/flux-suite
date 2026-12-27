#include "d3d12-context.h"

#include <limits>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>

namespace flux::broadcaster::engine {

void throw_if_failed(HRESULT hr, const char *what)
{
    if (SUCCEEDED(hr))
        return;
    char message[256];
    std::snprintf(message, sizeof(message), "%s failed (HRESULT 0x%08lX)", what, static_cast<unsigned long>(hr));
    throw std::runtime_error(message);
}

namespace {

/* To %TEMP%\flux-broadcaster-gpu.log and standard error, with the time. */
void writeGpuLog(const std::string &text)
{
    SYSTEMTIME now{};
    GetLocalTime(&now);
    char stamp[32];
    std::snprintf(stamp, sizeof stamp, "%04d-%02d-%02d %02d:%02d:%02d ", now.wYear, now.wMonth, now.wDay, now.wHour,
                  now.wMinute, now.wSecond);
    std::fprintf(stderr, "[D3D12] %s%s", stamp, text.c_str());
    wchar_t temp[MAX_PATH];
    const DWORD length = GetTempPathW(MAX_PATH, temp);
    FILE *file = nullptr;
    if (length > 0 && length < MAX_PATH &&
        _wfopen_s(&file, (std::wstring(temp) + L"flux-broadcaster-gpu.log").c_str(), L"a") == 0 && file) {
        std::fprintf(file, "%s%s", stamp, text.c_str());
        std::fclose(file);
    }
}

} // namespace

D3D12_RESOURCE_BARRIER transition_barrier(ID3D12Resource *resource, D3D12_RESOURCE_STATES before,
                                          D3D12_RESOURCE_STATES after)
{
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = resource;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = before;
    barrier.Transition.StateAfter = after;
    return barrier;
}

ComPtr<ID3D12Resource> create_texture_2d(ID3D12Device *device, std::uint32_t width, std::uint32_t height,
                                         DXGI_FORMAT format, D3D12_RESOURCE_FLAGS flags,
                                         D3D12_RESOURCE_STATES initial, const wchar_t *name,
                                         D3D12_HEAP_FLAGS heapFlags, const D3D12_CLEAR_VALUE *clear)
{
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;

    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width = width;
    desc.Height = height;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.Format = format;
    desc.SampleDesc.Count = 1;
    desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    desc.Flags = flags;

    ComPtr<ID3D12Resource> texture;
    throw_if_failed(device->CreateCommittedResource(&heap, heapFlags, &desc, initial, clear, IID_PPV_ARGS(&texture)),
                    "CreateCommittedResource (texture)");
    if (name)
        texture->SetName(name);
    return texture;
}

namespace {

std::string narrow(const wchar_t *text)
{
    const int size = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if (size <= 1)
        return {};
    std::string result(static_cast<std::size_t>(size - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, -1, result.data(), size, nullptr, nullptr);
    return result;
}

bool env_flag(const char *name)
{
    char *value = nullptr;
    std::size_t length = 0;
    if (_dupenv_s(&value, &length, name) != 0 || !value)
        return false;
    const bool on = value[0] != '\0' && value[0] != '0';
    std::free(value);
    return on;
}

int env_int(const char *name, int fallback)
{
    char *value = nullptr;
    std::size_t length = 0;
    if (_dupenv_s(&value, &length, name) != 0 || !value)
        return fallback;
    const int result = std::atoi(value);
    std::free(value);
    return result;
}

} // namespace

D3D12Context::D3D12Context()
{
    UINT factoryFlags = 0;
    if (env_flag("FLUX_BROADCASTER_D3D12_DEBUG")) {
        ComPtr<ID3D12Debug> debug;
        if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)))) {
            debug->EnableDebugLayer();
            factoryFlags |= DXGI_CREATE_FACTORY_DEBUG;
            m_debugLayer = true;
        }
    }
    throw_if_failed(CreateDXGIFactory2(factoryFlags, IID_PPV_ARGS(&m_factory)), "CreateDXGIFactory2");

    /* The adapter DXGI ranks first for performance, skipping software
     * adapters, unless an index is forced. */
    const int forced = env_int("FLUX_BROADCASTER_ADAPTER", -1);
    ComPtr<IDXGIAdapter1> candidate;
    for (UINT index = 0; m_factory->EnumAdapterByGpuPreference(index, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,
                                                               IID_PPV_ARGS(&candidate)) != DXGI_ERROR_NOT_FOUND;
         ++index) {
        DXGI_ADAPTER_DESC1 desc{};
        candidate->GetDesc1(&desc);
        if (forced >= 0 ? static_cast<int>(index) != forced : (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0)
            continue;
        if (FAILED(D3D12CreateDevice(candidate.Get(), D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&m_device))))
            continue;
        m_adapter = candidate;
        m_adapterLuid = desc.AdapterLuid;
        m_adapterName = narrow(desc.Description);
        break;
    }
    if (!m_device)
        throw std::runtime_error("No Direct3D 12 adapter with feature level 12_0");
    m_device->SetName(L"Flux Broadcaster device");

    if (m_debugLayer) {
        /* Debug-layer messages go to stderr as well as the debugger, so a
         * run without a debugger still shows them. */
        ComPtr<ID3D12InfoQueue1> info;
        if (SUCCEEDED(m_device.As(&info))) {
            DWORD cookie = 0;
            info->RegisterMessageCallback(
                [](D3D12_MESSAGE_CATEGORY, D3D12_MESSAGE_SEVERITY severity, D3D12_MESSAGE_ID, LPCSTR description,
                   void *) {
                    if (severity > D3D12_MESSAGE_SEVERITY_WARNING)
                        return;
                    /* Name the thread, so engine and interface messages can
                     * be told apart (both use this device). */
                    PWSTR thread = nullptr;
                    char name[64] = "?";
                    if (SUCCEEDED(GetThreadDescription(GetCurrentThread(), &thread)) && thread) {
                        WideCharToMultiByte(CP_UTF8, 0, thread, -1, name, sizeof(name), nullptr, nullptr);
                        LocalFree(thread);
                    }
                    std::fprintf(stderr, "[D3D12 %s, thread '%s'] %s\n",
                                 severity <= D3D12_MESSAGE_SEVERITY_ERROR ? "error" : "warning", name, description);
                },
                D3D12_MESSAGE_CALLBACK_FLAG_NONE, nullptr, &cookie);
        }
    }

    D3D12_COMMAND_QUEUE_DESC queueDesc{};
    queueDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    queueDesc.Priority = D3D12_COMMAND_QUEUE_PRIORITY_HIGH;
    if (FAILED(m_device->CreateCommandQueue(&queueDesc, IID_PPV_ARGS(&m_queue)))) {
        queueDesc.Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
        throw_if_failed(m_device->CreateCommandQueue(&queueDesc, IID_PPV_ARGS(&m_queue)), "CreateCommandQueue");
    }
    m_queue->SetName(L"Flux Broadcaster direct queue");
    queueDesc.Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
    throw_if_failed(m_device->CreateCommandQueue(&queueDesc, IID_PPV_ARGS(&m_interfaceQueue)),
                    "CreateCommandQueue (interface)");
    m_interfaceQueue->SetName(L"Flux Broadcaster interface queue");
    m_queue->GetTimestampFrequency(&m_timestampFrequency);

    for (FrameResources &frame : m_frames) {
        throw_if_failed(m_device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                         IID_PPV_ARGS(&frame.allocator)),
                        "CreateCommandAllocator");
        createUploadBuffer(frame, 16ull * 1024 * 1024);
    }
    throw_if_failed(m_device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, m_frames[0].allocator.Get(),
                                                nullptr, IID_PPV_ARGS(&m_list)),
                    "CreateCommandList");
    m_list->Close();

    throw_if_failed(m_device->CreateFence(0, D3D12_FENCE_FLAG_SHARED, IID_PPV_ARGS(&m_frameFence)),
                    "CreateFence");
    m_fenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);

    D3D12_DESCRIPTOR_HEAP_DESC srvDesc{};
    srvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    srvDesc.NumDescriptors = kSrvPerFrame * kFramesInFlight;
    srvDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    throw_if_failed(m_device->CreateDescriptorHeap(&srvDesc, IID_PPV_ARGS(&m_srvHeap)), "CreateDescriptorHeap (SRV)");
    m_srvSize = m_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

    D3D12_DESCRIPTOR_HEAP_DESC rtvDesc{};
    rtvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    rtvDesc.NumDescriptors = kRtvPerFrame * kFramesInFlight;
    throw_if_failed(m_device->CreateDescriptorHeap(&rtvDesc, IID_PPV_ARGS(&m_rtvHeap)), "CreateDescriptorHeap (RTV)");
    m_rtvSize = m_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);

    D3D12_QUERY_HEAP_DESC queryDesc{};
    queryDesc.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
    queryDesc.Count = 2 * kFramesInFlight;
    throw_if_failed(m_device->CreateQueryHeap(&queryDesc, IID_PPV_ARGS(&m_timestampHeap)), "CreateQueryHeap");

    D3D12_HEAP_PROPERTIES readbackHeap{};
    readbackHeap.Type = D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC bufferDesc{};
    bufferDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    bufferDesc.Width = sizeof(std::uint64_t) * 2 * kFramesInFlight;
    bufferDesc.Height = 1;
    bufferDesc.DepthOrArraySize = 1;
    bufferDesc.MipLevels = 1;
    bufferDesc.SampleDesc.Count = 1;
    bufferDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    throw_if_failed(m_device->CreateCommittedResource(&readbackHeap, D3D12_HEAP_FLAG_NONE, &bufferDesc,
                                                      D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                      IID_PPV_ARGS(&m_timestampReadback)),
                    "CreateCommittedResource (timestamps)");
}

D3D12Context::~D3D12Context()
{
    if (m_queue && m_frameFence)
        waitForGpu();
    if (m_fenceEvent)
        CloseHandle(m_fenceEvent);
}

void D3D12Context::createUploadBuffer(FrameResources &frame, std::uint64_t capacity)
{
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_UPLOAD;
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width = capacity;
    desc.Height = 1;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.SampleDesc.Count = 1;
    desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    frame.upload = nullptr;
    throw_if_failed(m_device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                                      D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                      IID_PPV_ARGS(&frame.upload)),
                    "CreateCommittedResource (upload)");
    frame.upload->SetName(L"Flux Broadcaster upload ring");
    D3D12_RANGE noRead{0, 0};
    void *mapped = nullptr;
    throw_if_failed(frame.upload->Map(0, &noRead, &mapped), "Map (upload)");
    frame.uploadCpu = static_cast<std::uint8_t *>(mapped);
    frame.uploadCapacity = capacity;
    frame.uploadUsed = 0;
}

ID3D12GraphicsCommandList *D3D12Context::beginFrame()
{
    FrameResources &frame = m_frames[m_frameIndex];
    if (frame.fenceValue)
        waitForFrameValue(frame.fenceValue);
    if (frame.timerWritten)
        readGpuTimer(frame, m_frameIndex);

    frame.srvUsed = 0;
    frame.rtvUsed = 0;
    frame.uploadUsed = 0;
    frame.retired.clear();
    throw_if_failed(frame.allocator->Reset(), "CommandAllocator::Reset");
    throw_if_failed(m_list->Reset(frame.allocator.Get(), nullptr), "CommandList::Reset");
    ID3D12DescriptorHeap *heaps[] = {m_srvHeap.Get()};
    m_list->SetDescriptorHeaps(1, heaps);
    return m_list.Get();
}

std::uint64_t D3D12Context::endFrame()
{
    throw_if_failed(m_list->Close(), "CommandList::Close");
    ID3D12CommandList *lists[] = {m_list.Get()};
    m_queue->ExecuteCommandLists(1, lists);

    FrameResources &frame = m_frames[m_frameIndex];
    frame.fenceValue = m_nextFenceValue++;
    m_queue->Signal(m_frameFence.Get(), frame.fenceValue);
    frame.waits.swap(m_waits);
    m_waits.clear();
    m_frameIndex = (m_frameIndex + 1) % kFramesInFlight;
    return frame.fenceValue;
}

void D3D12Context::waitForGpu()
{
    const std::uint64_t value = m_nextFenceValue++;
    m_queue->Signal(m_frameFence.Get(), value);
    waitForFrameValue(value);
}

void D3D12Context::waitOnQueue(ID3D12Fence *fence, std::uint64_t value, std::string what, bool releasable)
{
    m_queue->Wait(fence, value);
    m_waits.push_back({fence, value, std::move(what), releasable});
}

void D3D12Context::waitForFrameValue(std::uint64_t value)
{
    if (m_frameFence->GetCompletedValue() >= value)
        return;
    m_frameFence->SetEventOnCompletion(value, m_fenceEvent);
    const ULONGLONG begin = GetTickCount64();
    DWORD timeout = static_cast<DWORD>(m_stallReportSeconds * 1000.0);
    bool reported = false;
    while (WaitForSingleObject(m_fenceEvent, timeout) == WAIT_TIMEOUT) {
        reportStall(value, double(GetTickCount64() - begin) / 1000.0);
        reported = true;
        if (releaseStuckWaits())
            writeGpuLog("  released the waits for the interface: a picture may tear once\n");
        timeout = 60000;
    }
    if (reported)
        writeGpuLog("the GPU went on after " + std::to_string((GetTickCount64() - begin) / 1000) + " s\n");
}

bool D3D12Context::releaseStuckWaits()
{
    /* The interface's queue can end up behind a wait for a frame that itself
     * waits for that queue's "read done" signal. A torn monitor picture is
     * far better than a frozen program. */
    bool released = false;
    const auto release = [&](const std::vector<QueueWait> &waits) {
        for (const QueueWait &wait : waits)
            if (wait.releasable && wait.fence->GetCompletedValue() < wait.value)
                released = SUCCEEDED(wait.fence->Signal(wait.value)) || released;
    };
    for (const FrameResources &frame : m_frames)
        release(frame.waits);
    release(m_waits);
    return released;
}

void D3D12Context::reportStall(std::uint64_t value, double seconds) const
{
    char line[512];
    std::snprintf(line, sizeof line,
                  "GPU stall: the engine has waited %.1f s for frame %llu (the GPU is at %llu); device: 0x%08lX\n",
                  seconds, static_cast<unsigned long long>(value),
                  static_cast<unsigned long long>(m_frameFence->GetCompletedValue()),
                  static_cast<unsigned long>(m_device->GetDeviceRemovedReason()));
    std::string report = line;
    const auto list = [&](const std::vector<QueueWait> &waits, std::uint64_t frame) {
        for (const QueueWait &wait : waits) {
            const std::uint64_t at = wait.fence->GetCompletedValue();
            std::snprintf(line, sizeof line, "  frame %llu waits for %s: value %llu, signalled %llu%s\n",
                          static_cast<unsigned long long>(frame), wait.what.c_str(),
                          static_cast<unsigned long long>(wait.value), static_cast<unsigned long long>(at),
                          at < wait.value ? "  <-- MISSING" : "");
            report += line;
        }
    };
    for (const FrameResources &frame : m_frames)
        list(frame.waits, frame.fenceValue);
    list(m_waits, m_nextFenceValue);
    if (report.find("MISSING") == std::string::npos)
        report += "  no signal from elsewhere is missing: the GPU is held by its own work or an earlier queue\n";
    writeGpuLog(report);
}

DescriptorRange D3D12Context::allocateShaderVisible(std::uint32_t count)
{
    FrameResources &frame = m_frames[m_frameIndex];
    if (frame.srvUsed + count > kSrvPerFrame)
        throw std::runtime_error("Out of shader-visible descriptors for this frame");
    const std::uint32_t index = m_frameIndex * kSrvPerFrame + frame.srvUsed;
    frame.srvUsed += count;
    DescriptorRange range;
    range.cpu = m_srvHeap->GetCPUDescriptorHandleForHeapStart();
    range.cpu.ptr += static_cast<SIZE_T>(index) * m_srvSize;
    range.gpu = m_srvHeap->GetGPUDescriptorHandleForHeapStart();
    range.gpu.ptr += static_cast<UINT64>(index) * m_srvSize;
    return range;
}

D3D12_CPU_DESCRIPTOR_HANDLE D3D12Context::allocateRtv()
{
    FrameResources &frame = m_frames[m_frameIndex];
    if (frame.rtvUsed >= kRtvPerFrame)
        throw std::runtime_error("Out of render-target descriptors for this frame");
    D3D12_CPU_DESCRIPTOR_HANDLE handle = m_rtvHeap->GetCPUDescriptorHandleForHeapStart();
    handle.ptr += static_cast<SIZE_T>(m_frameIndex * kRtvPerFrame + frame.rtvUsed++) * m_rtvSize;
    return handle;
}

D3D12Context::UploadAllocation D3D12Context::allocateUpload(std::uint64_t size, std::uint64_t alignment)
{
    FrameResources &frame = m_frames[m_frameIndex];
    std::uint64_t offset = (frame.uploadUsed + alignment - 1) & ~(alignment - 1);
    if (offset + size > frame.uploadCapacity) {
        /* Commands already recorded this frame still read the current
         * buffer: retire it until this frame slot comes round again, and
         * continue in a larger one. */
        std::uint64_t capacity = frame.uploadCapacity;
        while (capacity < size + alignment)
            capacity *= 2;
        frame.retired.push_back(frame.upload);
        createUploadBuffer(frame, capacity * 2);
        offset = 0;
    }
    frame.uploadUsed = offset + size;
    return {frame.uploadCpu + offset, frame.upload.Get(), offset};
}

D3D12Context::VideoMemory D3D12Context::videoMemory()
{
    const std::uint64_t now = GetTickCount64();
    if (m_memoryLooked && now - m_memoryLooked < 1000)
        return m_memory;
    m_memoryLooked = now;
    ComPtr<IDXGIAdapter3> memory;
    DXGI_QUERY_VIDEO_MEMORY_INFO info{};
    m_memory = {std::numeric_limits<std::int64_t>::max(), 0};
    if (SUCCEEDED(m_adapter.As(&memory)) &&
        SUCCEEDED(memory->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info)))
        m_memory = {std::int64_t(info.Budget), std::int64_t(info.CurrentUsage)};
    return m_memory;
}

void D3D12Context::beginGpuTimer(ID3D12GraphicsCommandList *list)
{
    list->EndQuery(m_timestampHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, m_frameIndex * 2);
}

void D3D12Context::endGpuTimer(ID3D12GraphicsCommandList *list)
{
    list->EndQuery(m_timestampHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, m_frameIndex * 2 + 1);
    list->ResolveQueryData(m_timestampHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, m_frameIndex * 2, 2,
                           m_timestampReadback.Get(), sizeof(std::uint64_t) * 2 * m_frameIndex);
    m_frames[m_frameIndex].timerWritten = true;
}

void D3D12Context::readGpuTimer(FrameResources &frame, std::uint32_t index)
{
    D3D12_RANGE range{sizeof(std::uint64_t) * 2 * index, sizeof(std::uint64_t) * 2 * (index + 1)};
    void *mapped = nullptr;
    if (FAILED(m_timestampReadback->Map(0, &range, &mapped)))
        return;
    const auto *ticks = reinterpret_cast<const std::uint64_t *>(static_cast<std::uint8_t *>(mapped) + range.Begin);
    if (ticks[1] > ticks[0] && m_timestampFrequency)
        m_lastGpuMs = double(ticks[1] - ticks[0]) * 1000.0 / double(m_timestampFrequency);
    D3D12_RANGE noWrite{0, 0};
    m_timestampReadback->Unmap(0, &noWrite);
    frame.timerWritten = false;
}

} // namespace flux::broadcaster::engine
