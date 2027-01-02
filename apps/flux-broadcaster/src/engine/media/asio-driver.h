#pragma once

/* The interface ASIO drivers implement, in our own words: Steinberg's SDK is
 * not used. For the recording inputs here and the playback in Flux Vision. */

#include <windows.h>
#include <unknwn.h>

namespace flux::broadcaster::media {

inline constexpr long kAsioOk = 0;

enum AsioSampleType : long {
    kInt16 = 16, kInt24 = 17, kInt32 = 18, kFloat32 = 19, kFloat64 = 20,
    kInt32In16 = 24, kInt32In18 = 25, kInt32In20 = 26, kInt32In24 = 27,
};

enum AsioMessage : long {
    kSelectorSupported = 1, kEngineVersion = 2, kResetRequest = 3, kBufferSizeChange = 4, kResyncRequest = 5,
    kLatenciesChanged = 6,
};

#pragma pack(push, 4)
struct AsioChannelInfo {
    long channel;
    long isInput;
    long isActive;
    long channelGroup;
    long type;
    char name[32];
};
struct AsioBufferInfo {
    long isInput;
    long channel;
    void *buffers[2];
};
struct AsioCallbacks {
    void (*bufferSwitch)(long index, long directProcess);
    void (*sampleRateDidChange)(double rate);
    long (*message)(long selector, long value, void *message, double *opt);
    void *(*bufferSwitchTimeInfo)(void *time, long index, long directProcess);
};
#pragma pack(pop)

struct IAsioDriver : IUnknown {
    virtual long init(void *window) = 0; /* a boolean, the others are errors */
    virtual void getDriverName(char *name) = 0;
    virtual long getDriverVersion() = 0;
    virtual void getErrorMessage(char *text) = 0;
    virtual long start() = 0;
    virtual long stop() = 0;
    virtual long getChannels(long *inputs, long *outputs) = 0;
    virtual long getLatencies(long *input, long *output) = 0;
    virtual long getBufferSize(long *least, long *most, long *preferred, long *granularity) = 0;
    virtual long canSampleRate(double rate) = 0;
    virtual long getSampleRate(double *rate) = 0;
    virtual long setSampleRate(double rate) = 0;
    virtual long getClockSources(void *clocks, long *count) = 0;
    virtual long setClockSource(long reference) = 0;
    virtual long getSamplePosition(void *position, void *time) = 0;
    virtual long getChannelInfo(AsioChannelInfo *info) = 0;
    virtual long createBuffers(AsioBufferInfo *buffers, long channels, long size, AsioCallbacks *callbacks) = 0;
    virtual long disposeBuffers() = 0;
    virtual long controlPanel() = 0;
    virtual long future(long selector, void *opt) = 0;
    virtual long outputReady() = 0;
};

inline bool known_type(long type)
{
    return (type >= kInt16 && type <= kFloat64) || (type >= kInt32In16 && type <= kInt32In24);
}

} // namespace flux::broadcaster::media
