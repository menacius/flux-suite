#pragma once

/* The engine's Direct3D 12 device, queue and per-frame resources.
 *
 * One device and one direct queue serve the whole application: the engine
 * renders on them from its own thread, and the Qt Quick interface is handed
 * the same device and queue, so the preview samples the engine's textures
 * with no copy and no cross-queue synchronisation (submission order on the
 * shared queue is the synchronisation). */

#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <array>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace flux::broadcaster::engine {

using Microsoft::WRL::ComPtr;

inline constexpr std::uint32_t kFramesInFlight = 2;

/* A shader-visible descriptor range, valid for the frame it was allocated in. */
/* The textures of the compositor's descriptor table (t0, t1, t2:
 * compositor-pipelines.cpp); every table is made this size or larger. */
inline constexpr std::uint32_t kSrvTableSize = 3;

struct DescriptorRange {
    D3D12_CPU_DESCRIPTOR_HANDLE cpu{};
    D3D12_GPU_DESCRIPTOR_HANDLE gpu{};
};

class D3D12Context {
public:
    /* Creates the device on the highest-performance adapter (or the one
     * FLUX_BROADCASTER_ADAPTER names by index). Throws std::runtime_error. */
    D3D12Context();
    ~D3D12Context();

    D3D12Context(const D3D12Context &) = delete;
    D3D12Context &operator=(const D3D12Context &) = delete;

    ID3D12Device *device() const { return m_device.Get(); }
    ID3D12CommandQueue *queue() const { return m_queue.Get(); }
    /* The interface's (Qt Quick's) own queue on the device, at normal
     * priority: its frames never wait behind the engine's, nor the engine's
     * behind them. They meet through fences only. */
    ID3D12CommandQueue *interfaceQueue() const { return m_interfaceQueue.Get(); }
    IDXGIAdapter1 *adapter() const { return m_adapter.Get(); }
    LUID adapterLuid() const { return m_adapterLuid; }
    const std::string &adapterName() const { return m_adapterName; }
    bool debugLayer() const { return m_debugLayer; }

    /* Frame lifecycle, engine thread only. beginFrame() waits until the
     * resources of the frame kFramesInFlight back are free on the GPU. */
    ID3D12GraphicsCommandList *beginFrame();
    /* Submits and returns the fence value that marks this frame complete. */
    std::uint64_t endFrame();
    std::uint32_t frameIndex() const { return m_frameIndex; }
    /* The fence value endFrame() will signal for the frame being recorded. */
    std::uint64_t pendingFrameFenceValue() const { return m_nextFenceValue; }

    /* Fence for frame completion; shared so other devices (D3D11 capture)
     * can wait on it. */
    ID3D12Fence *frameFence() const { return m_frameFence.Get(); }
    std::uint64_t completedFrameValue() const { return m_frameFence->GetCompletedValue(); }
    void waitForGpu();

    /* The engine queue's waits for other work (the interface's reads, a
     * producer's copy): use this rather than queue()->Wait, so that a frame
     * the GPU never finishes says in the log whose signal is missing.
     * Engine thread only. */
    void waitOnQueue(ID3D12Fence *fence, std::uint64_t value, std::string what, bool releasable = false);
    /* How long the engine waits for the GPU before it writes that report to
     * %TEMP%\flux-broadcaster-gpu.log (it then keeps waiting). */
    void setStallReportSeconds(double seconds) { m_stallReportSeconds = seconds; }

    /* Per-frame descriptor allocation; reset in beginFrame(). */
    DescriptorRange allocateShaderVisible(std::uint32_t count);
    D3D12_CPU_DESCRIPTOR_HANDLE allocateRtv();
    std::uint32_t srvDescriptorSize() const { return m_srvSize; }
    ID3D12DescriptorHeap *shaderVisibleHeap() const { return m_srvHeap.Get(); }

    /* Upload memory for this frame (camera frames, images, constants).
     * Returns the CPU pointer and the buffer/offset to copy from. */
    struct UploadAllocation {
        void *cpu = nullptr;
        ID3D12Resource *buffer = nullptr;
        std::uint64_t offset = 0;
    };
    UploadAllocation allocateUpload(std::uint64_t size, std::uint64_t alignment = D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT);

    /* What Windows lets this process have of the card's memory and what it
     * has, in bytes; looked at once a second. Engine thread. */
    struct VideoMemory {
        std::int64_t budget = 0;
        std::int64_t used = 0;
    };
    VideoMemory videoMemory();

    /* GPU duration of the most recent completed frame, in milliseconds. */
    double lastGpuFrameMs() const { return m_lastGpuMs; }
    void beginGpuTimer(ID3D12GraphicsCommandList *list);
    void endGpuTimer(ID3D12GraphicsCommandList *list);

private:
    struct QueueWait {
        ComPtr<ID3D12Fence> fence;
        std::uint64_t value = 0;
        std::string what;
        /* The CPU may signal it to break a deadlock (releaseStuckWaits). */
        bool releasable = false;
    };

    struct FrameResources {
        ComPtr<ID3D12CommandAllocator> allocator;
        std::uint64_t fenceValue = 0;
        std::uint32_t srvUsed = 0;
        std::uint32_t rtvUsed = 0;
        ComPtr<ID3D12Resource> upload;
        std::vector<ComPtr<ID3D12Resource>> retired;
        std::uint8_t *uploadCpu = nullptr;
        std::uint64_t uploadCapacity = 0;
        std::uint64_t uploadUsed = 0;
        bool timerWritten = false;
        std::vector<QueueWait> waits; /* what the queue waited for in this frame */
    };

    void waitForFrameValue(std::uint64_t value);
    void reportStall(std::uint64_t value, double seconds) const;
    void createUploadBuffer(FrameResources &frame, std::uint64_t capacity);
    void readGpuTimer(FrameResources &frame, std::uint32_t index);

    ComPtr<IDXGIFactory6> m_factory;
    ComPtr<IDXGIAdapter1> m_adapter;
    ComPtr<ID3D12Device> m_device;
    ComPtr<ID3D12CommandQueue> m_queue;
    ComPtr<ID3D12CommandQueue> m_interfaceQueue;
    ComPtr<ID3D12GraphicsCommandList> m_list;
    ComPtr<ID3D12Fence> m_frameFence;
    HANDLE m_fenceEvent = nullptr;
    std::uint64_t m_nextFenceValue = 1;
    std::array<FrameResources, kFramesInFlight> m_frames;
    std::uint32_t m_frameIndex = 0;
    /* Signals, from the CPU, the releasable fences the frames in flight still
     * wait for; true when there were any. */
    bool releaseStuckWaits();
    std::vector<QueueWait> m_waits; /* of the frame being recorded */
    double m_stallReportSeconds = 3.0;

    static constexpr std::uint32_t kSrvPerFrame = 4096;
    static constexpr std::uint32_t kRtvPerFrame = 1024;
    ComPtr<ID3D12DescriptorHeap> m_srvHeap;
    ComPtr<ID3D12DescriptorHeap> m_rtvHeap;
    std::uint32_t m_srvSize = 0;
    std::uint32_t m_rtvSize = 0;

    ComPtr<ID3D12QueryHeap> m_timestampHeap;
    ComPtr<ID3D12Resource> m_timestampReadback;
    std::uint64_t m_timestampFrequency = 0;
    double m_lastGpuMs = 0.0;
    VideoMemory m_memory;
    std::uint64_t m_memoryLooked = 0; /* GetTickCount64 */

    LUID m_adapterLuid{};
    std::string m_adapterName;
    bool m_debugLayer = false;
};

/* Throws std::runtime_error with the call and HRESULT when hr fails. */
void throw_if_failed(HRESULT hr, const char *what);

/* A transition barrier for the whole resource. */
D3D12_RESOURCE_BARRIER transition_barrier(ID3D12Resource *resource, D3D12_RESOURCE_STATES before,
                                          D3D12_RESOURCE_STATES after);

/* A committed 2D texture in the default heap. */
ComPtr<ID3D12Resource> create_texture_2d(ID3D12Device *device, std::uint32_t width, std::uint32_t height,
                                         DXGI_FORMAT format, D3D12_RESOURCE_FLAGS flags,
                                         D3D12_RESOURCE_STATES initial, const wchar_t *name,
                                         D3D12_HEAP_FLAGS heapFlags = D3D12_HEAP_FLAG_NONE,
                                         const D3D12_CLEAR_VALUE *clear = nullptr);

} // namespace flux::broadcaster::engine
