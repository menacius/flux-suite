/* An example Flux Broadcaster plugin, in plain C: one of each thing a
 * plugin can offer.
 *
 *   Tremolo   an audio filter: the volume swings at a rate, by a depth.
 *   Plasma    a source: moving colour bands (BGRA, 640x360, 30 fps) and a
 *             beep each second, made on a thread of its own.
 *   example   remote requests (CallVendorRequest, vendorName "example"):
 *             "Ping" answers {"pong": true, "frames": <frames made>};
 *             "Announce" sends a VendorEvent "Announced" to the clients.
 *   Scene Automations: the condition "Example counter" (true from a count
 *             up) and the action "Count" that adds to it.
 *
 * Build it as a DLL and put it in the "plugins" folder of Flux
 * Broadcaster's data folder (or next to the program). See
 * sdk/README.md. */

#include "flux-broadcaster-plugin.h"

#include <windows.h>

#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PI 3.14159265358979

static const FluxHost *g_host;
static volatile LONG g_frames;

/* ---- Tremolo ---- */

static const FluxParam tremolo_params[] = {
    {"rate", "Rate", 0.1, 20.0, 0.1, 5.0, "Hz"},
    {"depth", "Depth", 0.0, 100.0, 1.0, 50.0, "%"},
};

typedef struct Tremolo {
    double rate, depth, phase;
} Tremolo;

static void *tremolo_create(void *plugin_data, const double *values)
{
    Tremolo *t = (Tremolo *)calloc(1, sizeof(Tremolo));
    (void)plugin_data;
    if (t) {
        t->rate = values[0];
        t->depth = values[1] / 100.0;
    }
    return t;
}

static void tremolo_destroy(void *instance)
{
    free(instance);
}

static void tremolo_process(void *instance, float *samples, uint32_t frames)
{
    Tremolo *t = (Tremolo *)instance;
    const double step = 2.0 * PI * t->rate / 48000.0;
    for (uint32_t i = 0; i < frames; ++i) {
        const float gain = (float)(1.0 - t->depth * 0.5 * (1.0 - cos(t->phase)));
        samples[2 * i] *= gain;
        samples[2 * i + 1] *= gain;
        t->phase += step;
        if (t->phase > 2.0 * PI)
            t->phase -= 2.0 * PI;
    }
}

/* ---- Plasma ---- */

static const FluxParam plasma_params[] = {
    {"speed", "Speed", 0.0, 5.0, 0.1, 1.0, "\xC3\x97"}, /* × */
    {"beep_db", "Beep level", -60.0, 0.0, 1.0, -20.0, "dB"},
};

typedef struct Plasma {
    FluxSourceHandle *source;
    double speed, beepGain;
    HANDLE thread;
    volatile LONG stop;
} Plasma;

static DWORD WINAPI plasma_run(void *arg)
{
    Plasma *p = (Plasma *)arg;
    const uint32_t w = 640, h = 360;
    uint8_t *pixels = (uint8_t *)malloc((size_t)w * h * 4);
    float audio[1600 * 2]; /* 1/30 s at 48 kHz */
    const double start = g_host->now(g_host);
    uint64_t frame = 0, sample = 0;
    if (!pixels)
        return 1;
    g_host->set_status(p->source, "Running");
    while (!p->stop) {
        const double t = (double)frame / 30.0;
        for (uint32_t y = 0; y < h; ++y) {
            uint8_t *row = pixels + (size_t)y * w * 4;
            for (uint32_t x = 0; x < w; ++x) {
                const double v = sin(x * 0.02 + t * p->speed * 2.0) + sin(y * 0.03 - t * p->speed * 1.3) +
                                 sin((x + y) * 0.015 + t * p->speed);
                row[4 * x + 0] = (uint8_t)(127.5 + 127.5 * sin(v * PI));       /* B */
                row[4 * x + 1] = (uint8_t)(127.5 + 127.5 * sin(v * PI + 2.0)); /* G */
                row[4 * x + 2] = (uint8_t)(127.5 + 127.5 * sin(v * PI + 4.0)); /* R */
                row[4 * x + 3] = 255;
            }
        }
        FluxVideoFrame f;
        memset(&f, 0, sizeof f);
        f.size = sizeof f;
        f.format = FLUX_PIXEL_BGRA;
        f.width = w;
        f.height = h;
        f.planes[0] = pixels;
        f.strides[0] = w * 4;
        f.time = start + t + 0.1;
        g_host->push_video(p->source, &f);
        InterlockedIncrement(&g_frames);

        /* A 1 kHz beep in the first 100 ms of each second. */
        for (uint32_t i = 0; i < 1600; ++i, ++sample) {
            const double s = (sample % 48000) < 4800 ? p->beepGain * sin(2.0 * PI * 1000.0 * sample / 48000.0) : 0.0;
            audio[2 * i] = audio[2 * i + 1] = (float)s;
        }
        g_host->push_audio(p->source, audio, 1600, start + t + 0.1);

        ++frame;
        /* Keep about 0.1 s ahead of the clock. */
        const double ahead = start + (double)frame / 30.0 - g_host->now(g_host);
        if (ahead > 0.0)
            Sleep((DWORD)(ahead * 1000.0));
    }
    free(pixels);
    return 0;
}

static void *plasma_create(void *plugin_data, FluxSourceHandle *source, const double *values)
{
    Plasma *p = (Plasma *)calloc(1, sizeof(Plasma));
    (void)plugin_data;
    if (!p)
        return NULL;
    p->source = source;
    p->speed = values[0];
    p->beepGain = pow(10.0, values[1] / 20.0);
    p->thread = CreateThread(NULL, 0, plasma_run, p, 0, NULL);
    if (!p->thread) {
        free(p);
        return NULL;
    }
    return p;
}

static void plasma_destroy(void *instance)
{
    Plasma *p = (Plasma *)instance;
    InterlockedExchange(&p->stop, 1);
    WaitForSingleObject(p->thread, INFINITE);
    CloseHandle(p->thread);
    free(p);
}

/* ---- Remote requests ---- */

static int example_request(void *plugin_data, const char *request_type, const char *request_json, void *responder,
                           void (*respond)(void *responder, const char *response_json), const char **comment)
{
    char json[256];
    (void)plugin_data;
    (void)request_json;
    if (strcmp(request_type, "Ping") == 0) {
        snprintf(json, sizeof json, "{\"pong\": true, \"frames\": %ld}", (long)g_frames);
        respond(responder, json);
        return 1;
    }
    if (strcmp(request_type, "Announce") == 0) {
        g_host->emit_vendor_event(g_host, "example", "Announced", "{\"hello\": \"from the example plugin\"}");
        respond(responder, "{}");
        return 1;
    }
    *comment = "The example vendor knows Ping and Announce.";
    return 0;
}

/* ---- Entry points ---- */

/* ---- Scene Automations ---- */

static double g_count;

static double number_setting(const FluxSetting *settings, uint32_t count, const char *key, double otherwise)
{
    uint32_t i;
    for (i = 0; i < count; ++i)
        if (strcmp(settings[i].key, key) == 0)
            return atof(settings[i].value);
    return otherwise;
}

static void automation_describe(void *plugin_data, const FluxSetting *settings, uint32_t count, void *page,
                                void (*add)(void *page, const FluxField *field))
{
    FluxField field;
    (void)plugin_data;
    (void)settings;
    (void)count;
    memset(&field, 0, sizeof field);
    field.size = sizeof field;
    field.type = FLUX_FIELD_NUMBER;
    field.key = "count";
    field.label = "count";
    field.value = "1";
    add(page, &field);
}

static int counter_test(void *plugin_data, const FluxSetting *settings, uint32_t count)
{
    (void)plugin_data;
    return g_count >= number_setting(settings, count, "count", 1);
}

static void counter_run(void *plugin_data, const FluxSetting *settings, uint32_t count)
{
    (void)plugin_data;
    g_count += number_setting(settings, count, "count", 1);
    /* The condition above may be true now. */
    g_host->automation_changed(g_host);
}

FLUX_PLUGIN_EXPORT int flux_plugin_load(const FluxHost *host, void **plugin_data)
{
    if (host->api_version < FLUX_PLUGIN_API_VERSION)
        return 0;
    g_host = host;
    *plugin_data = NULL;

    if (host->size >= offsetof(FluxHost, describe_plugin) + sizeof host->describe_plugin) {
        FluxPluginInfo about;
        memset(&about, 0, sizeof about);
        about.size = sizeof about;
        about.name = "Example";
        about.icon = "variable";
        about.version = "1.0";
        about.description = "One of each thing a plugin can offer.";
        host->describe_plugin(host, &about);
    }

    FluxAudioFilterInfo tremolo;
    memset(&tremolo, 0, sizeof tremolo);
    tremolo.size = sizeof tremolo;
    tremolo.id = "com.flux.example.tremolo";
    tremolo.label = "Tremolo";
    tremolo.params = tremolo_params;
    tremolo.param_count = 2;
    tremolo.create = tremolo_create;
    tremolo.destroy = tremolo_destroy;
    tremolo.process = tremolo_process;
    host->register_audio_filter(host, &tremolo);

    FluxSourceInfo plasma;
    memset(&plasma, 0, sizeof plasma);
    plasma.size = sizeof plasma;
    plasma.id = "com.flux.example.plasma";
    plasma.label = "Plasma";
    plasma.params = plasma_params;
    plasma.param_count = 2;
    plasma.has_audio = 1;
    plasma.create = plasma_create;
    plasma.destroy = plasma_destroy;
    host->register_source(host, &plasma);

    if (host->size >= offsetof(FluxHost, automation_changed) + sizeof host->automation_changed) {
        FluxAutomationInfo automation;
        memset(&automation, 0, sizeof automation);
        automation.size = sizeof automation;
        automation.kind = FLUX_AUTOMATION_CONDITION;
        automation.id = "counter";
        automation.label = "Example counter";
        automation.describe = automation_describe;
        automation.test = counter_test;
        host->register_automation(host, &automation);
        automation.kind = FLUX_AUTOMATION_ACTION;
        automation.id = "count";
        automation.label = "Count";
        automation.test = NULL;
        automation.run = counter_run;
        host->register_automation(host, &automation);
    }

    host->register_vendor(host, "example", example_request);
    host->log(host, FLUX_LOG_INFO, "Example plugin ready: Tremolo, Plasma, vendor \"example\"");
    return FLUX_PLUGIN_API_VERSION;
}

FLUX_PLUGIN_EXPORT void flux_plugin_unload(void *plugin_data)
{
    (void)plugin_data;
    g_host = NULL;
}
