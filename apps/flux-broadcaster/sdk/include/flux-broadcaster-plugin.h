/* Flux Broadcaster plugin SDK, API version 1.
 *
 * A plugin is a DLL with a plain C ABI, so it can be written in C, C++,
 * Rust or anything that exports C functions. Flux Broadcaster loads every
 * DLL in its own "plugins" folder (next to the program) and in the
 * "plugins" folder of its data folder, at start-up.
 *
 * The DLL exports two functions (FLUX_PLUGIN_EXPORT):
 *
 *   int  flux_plugin_load(const FluxHost *host, void **plugin_data);
 *   void flux_plugin_unload(void *plugin_data);
 *
 * flux_plugin_load registers what the plugin offers through the host's
 * functions, keeps the host pointer (valid until unload) and returns
 * FLUX_PLUGIN_API_VERSION; any other value refuses to load. Whatever it
 * stores in *plugin_data comes back to every callback.
 *
 * What a plugin can offer in version 1:
 *   - audio filters, in a source's Filters page next to the built-in ones;
 *   - sources: pictures (and sound) the plugin makes or receives, pushed
 *     from its own thread;
 *   - requests of the remote API (obs-websocket's CallVendorRequest), and
 *     events to its clients (VendorEvent).
 *
 * Every structure starts with its size, so later versions can add fields
 * at the end: set it to sizeof the structure. Strings are UTF-8 and only
 * need to live for the duration of the call, except ids, labels and
 * parameter tables, which must live until unload. Nothing here throws;
 * a plugin must not let a C++ exception cross the boundary.
 *
 * Audio is 48 kHz stereo, interleaved 32-bit float. Pictures are 8-bit
 * BGRA (straight alpha), BGRX or NV12 (BT.709 limited range). Times are on
 * the media clock (FluxHost.now), in seconds. */

#ifndef FLUX_BROADCASTER_PLUGIN_H
#define FLUX_BROADCASTER_PLUGIN_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FLUX_PLUGIN_API_VERSION 1

#ifdef _WIN32
#define FLUX_PLUGIN_EXPORT __declspec(dllexport)
#else
#define FLUX_PLUGIN_EXPORT __attribute__((visibility("default")))
#endif

typedef struct FluxHost FluxHost;
/* A source instance on the host side: where its pictures and sound go. */
typedef struct FluxSourceHandle FluxSourceHandle;

enum FluxLogLevel { FLUX_LOG_DEBUG = 0, FLUX_LOG_INFO = 1, FLUX_LOG_WARNING = 2, FLUX_LOG_ERROR = 3 };

/* A number the user sets, shown as a field with its unit. */
typedef struct FluxParam {
    const char *key;   /* saved with the filter or source */
    const char *label;
    double min, max, step, default_value;
    const char *unit;  /* "dB", "ms", "%", "Hz" or "" */
} FluxParam;

/* ---- Audio filters ---- */

typedef struct FluxAudioFilterInfo {
    uint32_t size;      /* sizeof(FluxAudioFilterInfo) */
    const char *id;     /* unique and stable: "com.example.tremolo" */
    const char *label;  /* "Tremolo" */
    const FluxParam *params;
    uint32_t param_count;
    /* values: one per parameter, in the order of params. Called on any
     * thread; returns the instance, or null on failure. */
    void *(*create)(void *plugin_data, const double *values);
    void (*destroy)(void *instance);
    /* In place, `frames` stereo frames. Called on the audio thread, one
     * call at a time per instance; must not block. */
    void (*process)(void *instance, float *samples, uint32_t frames);
} FluxAudioFilterInfo;

/* ---- Sources ---- */

enum FluxPixelFormat { FLUX_PIXEL_BGRA = 0, FLUX_PIXEL_BGRX = 1, FLUX_PIXEL_NV12 = 2 };

typedef struct FluxVideoFrame {
    uint32_t size;      /* sizeof(FluxVideoFrame) */
    uint32_t format;    /* FluxPixelFormat */
    uint32_t width, height;
    /* BGRA, BGRX: one plane. NV12: Y then interleaved CbCr; width and
     * height even. */
    const uint8_t *planes[2];
    uint32_t strides[2]; /* bytes per row */
    /* When to show it, media clock seconds; below 0: as soon as possible. */
    double time;
} FluxVideoFrame;

typedef struct FluxSourceInfo {
    uint32_t size;      /* sizeof(FluxSourceInfo) */
    const char *id;     /* unique and stable: "com.example.plasma" */
    const char *label;  /* shown in Add source */
    const FluxParam *params;
    uint32_t param_count;
    uint32_t has_audio; /* 1: it pushes sound, and shows in the mixer */
    /* The host made a source of this kind; push its frames to `source`
     * (from any thread, until destroy returns). Returns the instance. */
    void *(*create)(void *plugin_data, FluxSourceHandle *source, const double *values);
    /* Stop pushing before returning. */
    void (*destroy)(void *instance);
} FluxSourceInfo;

/* ---- Remote API ---- */

/* Answers CallVendorRequest {vendorName, requestType, requestData}.
 * request_json is requestData as JSON ("{}" when absent). Call respond at
 * most once, before returning, with the responseData object as JSON;
 * return 1 for success, 0 for failure (comment: why, or null). */
typedef int (*FluxVendorRequestHandler)(void *plugin_data, const char *request_type, const char *request_json,
                                        void *responder, void (*respond)(void *responder, const char *response_json),
                                        const char **comment);

/* ---- The host ---- */

struct FluxHost {
    uint32_t size;        /* sizeof(FluxHost) as the host knows it */
    uint32_t api_version; /* FLUX_PLUGIN_API_VERSION of the host */
    const char *host_version; /* "0.1.0" */

    void (*log)(const FluxHost *host, int level, const char *message);
    /* The media clock, seconds. */
    double (*now)(const FluxHost *host);

    /* Registration, during flux_plugin_load only. 1 on success, 0 if the id
     * is taken or the structure is not valid. The info structures are
     * copied; their strings and tables must live until unload. */
    int (*register_audio_filter)(const FluxHost *host, const FluxAudioFilterInfo *info);
    int (*register_source)(const FluxHost *host, const FluxSourceInfo *info);
    /* vendor: the vendorName clients use, the plugin's own. */
    int (*register_vendor)(const FluxHost *host, const char *vendor, FluxVendorRequestHandler handler);

    /* A source's picture and sound, from any thread. The frame is copied. */
    void (*push_video)(FluxSourceHandle *source, const FluxVideoFrame *frame);
    /* frames stereo frames at 48 kHz; time of the first one (media clock),
     * below 0 to follow the previous block. */
    void (*push_audio)(FluxSourceHandle *source, const float *samples, uint32_t frames, double time);
    /* A short state for the interface ("Connected", "Waiting for…"). */
    void (*set_status)(FluxSourceHandle *source, const char *status);

    /* A VendorEvent to remote clients that asked for vendor events. */
    void (*emit_vendor_event)(const FluxHost *host, const char *vendor, const char *event_type, const char *event_json);
};

/* What the DLL exports. */
typedef int (*FluxPluginLoad)(const FluxHost *host, void **plugin_data);
typedef void (*FluxPluginUnload)(void *plugin_data);

#ifdef __cplusplus
}
#endif

#endif /* FLUX_BROADCASTER_PLUGIN_H */
