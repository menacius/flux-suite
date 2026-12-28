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
 * And, from Flux Broadcaster 0.8.76:
 *   - video filters, on a source, a scene or a group: the plugin looks at a
 *     small copy of the picture and says which parts of it to pixelate or
 *     blur; the application draws that on the GPU.
 * And, from Flux Broadcaster 0.8.80:
 *   - its own name, icon, version and description (describe_plugin). A
 *     plugin with sources is a kind of its own in Add Source, by that name
 *     and icon; its pages in Settings and its sources have the icon too;
 *   - the application's actions (all that a hotkey can be set for) to list
 *     and run, and its states (recording, a scene on the program...) to
 *     read: what a control surface needs (list_actions, run_action,
 *     list_states, state);
 *   - conditions and actions of its own in Scene Automations
 *     (register_automation);
 *   - a page of Settings drawn by the plugin's own QML.
 * And, from Flux Broadcaster 0.8.90:
 *   - commands of its own that keys can be set for (register_action).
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
/* Who the plugin is, for the interface. Any of the texts may be NULL. */
typedef struct FluxPluginInfo {
    uint32_t size;    /* sizeof(FluxPluginInfo) */
    const char *name; /* NULL: the title of its first dock or settings page */
    /* One of the application's icon names, or the "qrc:/..." of an SVG of the
     * plugin's own. It is drawn in the theme's colours: only its shape counts.
     * NULL: <the DLL's name>.svg beside the DLL, else its first dock's icon. */
    const char *icon;
    const char *version;
    const char *author;
    const char *description; /* a sentence */
} FluxPluginInfo;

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
    FLUX_FIELD_BUTTON = 6,
    /* Scene Automations only (FluxAutomationInfo): */
    FLUX_FIELD_NUMBER = 7, /* placeholder: its unit */
    FLUX_FIELD_COLOR = 8   /* "#rrggbb" */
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
    /* Since 0.8.80, optional: the page is QML of the plugin's instead (see
     * FluxDockInfo), and describe and change may be NULL. Its root is an Item
     * with a property `backend`. The page gives it its size; it scrolls by
     * itself if it needs to. An older application needs the two callbacks. */
    const char *qml_url;
    void *(*backend)(void *plugin_data); /* the QObject* the QML gets */
} FluxSettingsPageInfo;

/* ---- Actions and states ---- */

/* Something the application does, as Settings > Hotkeys lists it. */
typedef struct FluxAction {
    uint32_t size; /* sizeof(FluxAction) as the host knows it */
    const char *id;    /* stable: may be saved. Those of scenes, sources...
                        * belong to the scene collection */
    const char *group; /* the heading it is under */
    const char *label;
    const char *state; /* the state that shows it (list_states), or "" */
    uint32_t holds;    /* 1: it also does something when released (push-to-talk) */
} FluxAction;

/* ---- Scene Automations ---- */

enum FluxAutomationKind { FLUX_AUTOMATION_CONDITION = 0, FLUX_AUTOMATION_ACTION = 1 };

/* A type of condition or action, next to the built-in ones. The user's
 * choices are saved in the macro, by the keys of the fields. Every call is on
 * the interface thread. */
typedef struct FluxAutomationInfo {
    uint32_t size;     /* sizeof(FluxAutomationInfo) */
    uint32_t kind;     /* FluxAutomationKind */
    const char *id;    /* unique in the plugin and stable */
    const char *label; /* "Logitech key" */
    /* Its controls, for what is chosen now (settings): calls add once per
     * field, in order. FluxField.value is the starting value. Cheap: asked
     * often. Text, choice, toggle, number, colour and note fields. */
    void (*describe)(void *plugin_data, const FluxSetting *settings, uint32_t setting_count, void *page,
                     void (*add)(void *page, const FluxField *field));
    /* A condition: 1 while it is true. Asked four times a second, and at
     * automation_changed. */
    int (*test)(void *plugin_data, const FluxSetting *settings, uint32_t setting_count);
    /* An action: do it now, without blocking. */
    void (*run)(void *plugin_data, const FluxSetting *settings, uint32_t setting_count);
} FluxAutomationInfo;

enum FluxListKind { FLUX_LIST_SCENES = 0, FLUX_LIST_VIDEO_SOURCES = 1, FLUX_LIST_AUDIO_SOURCES = 2 };

/* ---- Video filters ---- */

enum FluxParamType {
    FLUX_PARAM_NUMBER = 0,  /* a slider with a value */
    FLUX_PARAM_TOGGLE = 1,  /* 0 or 1 */
    FLUX_PARAM_CHOICE = 2,  /* the index of one of `options` */
    FLUX_PARAM_HEADING = 3  /* a title over the settings after it; its value is 0 */
};

typedef struct FluxFilterParam {
    const char *key;   /* saved with the filter */
    const char *label;
    const char *unit;
    uint32_t type;     /* FluxParamType */
    double min, max, step, default_value;
    const char *const *options; /* choices */
    uint32_t option_count;
} FluxFilterParam;

enum FluxRegionEffect {
    FLUX_REGION_NONE = 0, /* left as it is (still listed in the picker) */
    FLUX_REGION_PIXELATE = 1,
    FLUX_REGION_BLUR = 2
};

/* A part of the picture, in fractions of its width and height. */
typedef struct FluxRegion {
    uint32_t id;     /* what pick() is given; 0: cannot be picked */
    uint32_t effect; /* FluxRegionEffect */
    float x, y, width, height;
    float cells;     /* blocks across the longer side of the region: fewer hide more */
} FluxRegion;

#define FLUX_MAX_REGIONS 128

enum FluxVideoFilterFlags {
    /* The Filters page shows the picture with the regions, to click. */
    FLUX_VIDEO_FILTER_PICKABLE = 1,
    /* The filter hides something private: if the plugin is later missing, the
     * whole picture is pixelated rather than shown. */
    FLUX_VIDEO_FILTER_PRIVATE = 2
};

/* The calls on an instance come one at a time, from the engine thread or the
 * interface thread. None may block: do slow work (loading a model, analysing)
 * on a thread of the plugin's own. */
typedef struct FluxVideoFilterInfo {
    uint32_t size;      /* sizeof(FluxVideoFilterInfo) */
    const char *id;     /* unique and stable */
    const char *label;
    const FluxFilterParam *params;
    uint32_t param_count;
    uint32_t flags;     /* FluxVideoFilterFlags */
    /* values: one per parameter, in the order of params. */
    void *(*create)(void *plugin_data, const double *values);
    void (*destroy)(void *instance);
    /* The values changed. */
    void (*set)(void *instance, const double *values);
    /* Every frame: the longer side, in pixels, of the picture wanted now, or 0
     * for none. */
    uint32_t (*wants_picture)(void *instance);
    /* A picture asked for (BGRA, the filters before this one applied), a
     * frame or two after it was shown. Valid during the call only. */
    void (*picture)(void *instance, const FluxVideoFrame *frame);
    /* Every frame: the regions now. Writes up to `capacity`, returns how many. */
    uint32_t (*regions)(void *instance, FluxRegion *regions, uint32_t capacity);
    /* Optional: the user clicked a region in the picker. */
    void (*pick)(void *instance, uint32_t region_id);
    /* Optional: a short state for the Filters page, valid until the next call. */
    const char *(*status)(void *instance);
} FluxVideoFilterInfo;

/* ---- Remote API ---- */

/* Answers CallVendorRequest {vendorName, requestType, requestData}.
 * request_json is requestData as JSON ("{}" when absent). Call respond at
 * most once, before returning, with the responseData object as JSON;
 * return 1 for success, 0 for failure (comment: why, or null). */
typedef int (*FluxVendorRequestHandler)(void *plugin_data, const char *request_type, const char *request_json,
                                        void *responder, void (*respond)(void *responder, const char *response_json),
                                        const char **comment);

/* ---- The host ---- */

/* A command of the plugin's own that keys can be set for, in Settings >
 * Hotkeys under the plugin's name. From Flux Broadcaster 0.8.90. */
typedef struct FluxActionInfo {
    uint32_t size;
    const char *id;           /* the plugin's own, e.g. "next" */
    const char *label;
    /* The keys it has until the user sets others, e.g. "PgDown" or
     * "Ctrl+Alt+N"; null for none. They act while the main window is active. */
    const char *default_keys;
    /* On the interface thread: 1 pressed, 0 let go (when `holds`). */
    void (*run)(void *plugin_data, const char *id, int pressed);
    uint32_t holds;
} FluxActionInfo;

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

    /* During flux_plugin_load. Since 0.8.76: check that size covers it. */
    int (*register_video_filter)(const FluxHost *host, const FluxVideoFilterInfo *info);

    /* During flux_plugin_load; the texts are copied. Since 0.8.80: check that
     * size covers it. */
    int (*describe_plugin)(const FluxHost *host, const FluxPluginInfo *info);

    /* Since 0.8.80 too: check that size covers them. On the interface thread,
     * once the interface is up. */

    /* Every action there is now. They change with the scenes, sources and
     * outputs. The item and its strings are valid during the call only. */
    void (*list_actions)(const FluxHost *host, void *context, void (*item)(void *context, const FluxAction *action));
    /* As if its hotkey was pressed (1) or let go (0). Always give both: an
     * action that holds ends with the second. 1 when there is such an action
     * and it can act now. */
    int (*run_action)(const FluxHost *host, const char *id, int pressed);
    /* What can be true or false: "recording", "scene.3.program"... */
    void (*list_states)(const FluxHost *host, void *context,
                        void (*item)(void *context, const char *id, const char *group, const char *label));
    /* 1, 0, or -1 when there is no such state now. Cheap enough to ask for
     * the few you show, ten times a second. */
    int (*state)(const FluxHost *host, const char *id);
    /* During flux_plugin_load. */
    int (*register_automation)(const FluxHost *host, const FluxAutomationInfo *info);
    /* One of the plugin's conditions may have changed: the macros are looked
     * at now, so that a short press is not missed. */
    void (*automation_changed)(const FluxHost *host);
    /* The scene collection now, by name. The ids of scenes, sources, macros
     * and the like mean something within it only: keep what you save about
     * them by collection. The text lasts until the next call. */
    const char *(*collection)(const FluxHost *host);
    /* A folder of the plugin's own for what it saves; it exists. The text
     * lasts until the next call. */
    const char *(*data_folder)(const FluxHost *host);

    /* Since 0.8.90: check that size covers it. During flux_plugin_load. */
    int (*register_action)(const FluxHost *host, const FluxActionInfo *info);
};

/* What the DLL exports. */
typedef int (*FluxPluginLoad)(const FluxHost *host, void **plugin_data);
typedef void (*FluxPluginUnload)(void *plugin_data);

#ifdef __cplusplus
}
#endif

#endif /* FLUX_BROADCASTER_PLUGIN_H */
