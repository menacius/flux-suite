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
 * And, from Flux Broadcaster 0.8.71 (check host->size):
 *   - a dock of its own among the interface's docks;
 *   - a page of settings inside the application's Settings;
 *   - sources with text settings, added to the scene by the plugin;
 *   - the program, preview, a scene or a source, captured for the plugin to
 *     send somewhere.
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

/* A text setting of a source, saved with it. */
typedef struct FluxSetting {
    const char *key;
    const char *value;
} FluxSetting;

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
    /* Since 0.8.71, optional: used instead of create, with every text
     * setting of the source (those given to add_source, and the numbers). */
    void *(*create_with_settings)(void *plugin_data, FluxSourceHandle *source, const double *values,
                                  const FluxSetting *settings, uint32_t setting_count);
} FluxSourceInfo;

/* ---- Captures ---- */

typedef struct FluxCapture FluxCapture;

enum FluxCaptureFrom {
    FLUX_CAPTURE_NONE = 0,
    FLUX_CAPTURE_PROGRAM = 1,
    FLUX_CAPTURE_PREVIEW = 2, /* studio mode's; the program without it */
    FLUX_CAPTURE_SCENE = 3,   /* id: from list(FLUX_LIST_SCENES) */
    FLUX_CAPTURE_SOURCE = 4   /* id: from list(FLUX_LIST_VIDEO/AUDIO_SOURCES) */
};

typedef struct FluxCaptureInfo {
    uint32_t size; /* sizeof(FluxCaptureInfo) */
    uint32_t video_from, audio_from; /* FluxCaptureFrom */
    const char *video_id, *audio_id; /* for SCENE and SOURCE */
    /* The picture is fitted into this box (0: the canvas's or source's own
     * size) at up to this rate (0: every frame). */
    uint32_t max_width, max_height;
    double fps;
    /* 1: the sound leaves out the calling plugin's own sources (mix-minus),
     * so what came from a far end is not sent back to it. It does not reach
     * into a source captured by id. */
    uint32_t exclude_own_audio;
    void *context;
    /* NV12, on a thread of the capture's. The frame is only valid during the
     * call. Null: no picture. */
    void (*video)(void *context, const FluxVideoFrame *frame);
    /* 48 kHz stereo, on the mixer thread; must not block. Null: no sound. */
    void (*audio)(void *context, const float *samples, uint32_t frames, double time);
} FluxCaptureInfo;

/* ---- Docks ---- */

/* A dock's content is QML of the plugin's, so the plugin is built with the
 * same Qt as the application. */
typedef struct FluxDockInfo {
    uint32_t size; /* sizeof(FluxDockInfo) */
    const char *id;
    const char *title;
    const char *icon;    /* one of the application's icon names, the "qrc:/..." of an
                          * SVG of the plugin's own, or NULL */
    const char *qml_url; /* e.g. "qrc:/my-plugin/Dock.qml"; its root is an
                          * Item with a property `backend`, and optionally a
                          * Component `titleButtons` for the dock's title bar */
    /* The QObject* the QML gets as `backend`: the same one every time, owned
     * by the plugin. NULL: none. Interface thread. */
    void *(*backend)(void *plugin_data);
} FluxDockInfo;

/* A dot on a dock's tab. The colours are the theme's. */
enum FluxBadge {
    FLUX_BADGE_NONE = 0,
    FLUX_BADGE_SUCCESS = 1, /* green */
    FLUX_BADGE_LIVE = 2,    /* red */
    FLUX_BADGE_WARNING = 3, /* yellow */
    FLUX_BADGE_ACCENT = 4
};

/* ---- Settings pages ---- */

enum FluxFieldType {
    FLUX_FIELD_HEADING = 0, /* label only */
    FLUX_FIELD_NOTE = 1,    /* label only */
    FLUX_FIELD_TEXT = 2,
    FLUX_FIELD_PASSWORD = 3,
    FLUX_FIELD_CHOICE = 4,
    FLUX_FIELD_TOGGLE = 5, /* value "0" or "1" */
    FLUX_FIELD_BUTTON = 6
};

typedef struct FluxChoice {
    const char *value;
    const char *label;
} FluxChoice;

/* One row of a page, drawn with the application's own controls. */
typedef struct FluxField {
    uint32_t size; /* sizeof(FluxField) */
    uint32_t type; /* FluxFieldType */
    const char *key;
    const char *label;
    const char *value;       /* never a stored secret: for a password, any filler
                              * means one is set (shown as dots) */
    const char *placeholder; /* text and password */
    const FluxChoice *choices;
    uint32_t choice_count;
    uint32_t disabled; /* 1: shown, not changeable */
} FluxField;

typedef struct FluxSettingsPageInfo {
    uint32_t size; /* sizeof(FluxSettingsPageInfo) */
    const char *id;
    const char *title; /* in the list of Settings */
    /* Calls add once per field, in order. Asked again while the page shows,
     * so it must be cheap. */
    void (*describe)(void *plugin_data, void *page, void (*add)(void *page, const FluxField *field));
    /* A field changed, or a button was pressed (value ""). */
    void (*change)(void *plugin_data, const char *key, const char *value);
} FluxSettingsPageInfo;

enum FluxListKind { FLUX_LIST_SCENES = 0, FLUX_LIST_VIDEO_SOURCES = 1, FLUX_LIST_AUDIO_SOURCES = 2 };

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

    /* ---- Since 0.8.71: check that size covers them ---- */

    /* During flux_plugin_load: a dock among the application's own, placed,
     * tabbed, hidden and saved with the layout like them. */
    int (*register_dock)(const FluxHost *host, const FluxDockInfo *info);

    /* Everything below: on the interface thread only, once the interface is
     * up (from a dock, a timer...), not from flux_plugin_load. */

    /* Null on failure. Stop every capture before the application quits. */
    FluxCapture *(*capture_start)(const FluxHost *host, const FluxCaptureInfo *info);
    /* No callback runs once it returns. */
    void (*capture_stop)(const FluxHost *host, FluxCapture *capture);
    /* The scenes, or the sources with picture or sound (never the plugin's
     * own). */
    void (*list)(const FluxHost *host, uint32_t kind, void *context,
                 void (*item)(void *context, const char *id, const char *name));
    /* Adds a source of one of the plugin's kinds to the edited scene (the
     * preview in studio mode). One with the same kind and settings is used
     * again. 1 when it is in the scene. */
    int (*add_source)(const FluxHost *host, const char *source_id, const char *name, const FluxSetting *settings,
                      uint32_t setting_count);

    /* During flux_plugin_load: a page in Settings. Both callbacks run on the
     * interface thread. */
    int (*register_settings_page)(const FluxHost *host, const FluxSettingsPageInfo *info);
    /* Opens Settings at one of this plugin's pages. Interface thread. */
    void (*show_settings_page)(const FluxHost *host, const char *id);

    /* The badge of one of this plugin's docks (a FluxBadge; NONE removes
     * it). `alternate` other than NONE: the dot changes between the two.
     * The user chooses its corner and whether it also shows while the dock
     * is in front. Interface thread. Since 0.8.72: check that size covers
     * it. */
    void (*set_dock_badge)(const FluxHost *host, const char *dock_id, uint32_t badge, uint32_t alternate);

    /* The language of the interface: "en", "el". It stays the same until the
     * app is closed, so ask once, in flux_plugin_load, before registering
     * anything that has a title, and install your translation then (a Qt
     * plugin: a QTranslator on the application). The string is the host's.
     * Since 0.8.73: check that size covers it. */
    const char *(*language)(const FluxHost *host);
};

/* What the DLL exports. */
typedef int (*FluxPluginLoad)(const FluxHost *host, void **plugin_data);
typedef void (*FluxPluginUnload)(void *plugin_data);

#ifdef __cplusplus
}
#endif

#endif /* FLUX_BROADCASTER_PLUGIN_H */
