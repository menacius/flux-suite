#pragma once

/* Outputs (streams, recordings, replay buffers) and the audio mixer, for
 * QML.
 *
 * Owns the output manager (encoders, muxers, mixer) and the list of
 * outputs, stored as JSON next to the scene collection. Each output has its
 * own feed (a canvas, or one source for an ISO recording), size, target and
 * encoder settings; outputs that end up with the same feed, size and
 * encoder settings share one encode. Secrets (stream keys, WHIP tokens) are
 * encrypted for the Windows user (DPAPI) and never reach the interface. */

#include "engine/media/output-manager.h"
#include "engine/media/audio-filters.h"

#include "engine/media/audio-mixer.h"
#include "engine/media/encoding-profiles.h"

#include <atomic>
#include <QHash>
#include <QHash>
#include <QObject>
#include <QThreadPool>
#include <QThreadPool>
#include <array>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>
#include <QJsonArray>
#include <QtQml/qqmlregistration.h>

#include <memory>

class QQmlEngine;
class QJSEngine;
class FileNamer;

class PluginBridge;

class OutputController : public QObject {
    Q_OBJECT
    friend class PluginBridge; /* captures: the mixer and the sinks */
    QML_ELEMENT
    QML_SINGLETON

    /* Each output's settings (no secrets): id, name, kind, goLive, protocol,
     * server, hasKey, folder, format, feed, feedLabel, width, height, codec, color,
     * rateControl, bitrate, cq, preset, keyframeSeconds, audioBitrate,
     * replaySeconds, profile (the encoding profile its settings are, "" for
     * settings of its own), enabled, downstreamKeys, hotkeys. */
    Q_PROPERTY(QVariantList outputs READ outputs NOTIFY outputsChanged)
    /* Output id -> state (off, connecting, live, reconnecting, failed), time,
     * kbps, dropped, droppedPercent, megabytes, error, target, encode
     * ("A", "B"...), encodeLabel, shared (outputs in the same encode),
     * lastSaved, quality (streams, as connectionQuality), congestion (percent).
     * time: how long the output has been running, without what a recording
     * was paused; state is "paused" then. */
    Q_PROPERTY(QVariantMap status READ status NOTIFY statusChanged)
    /* Running encodes: letter, label, feedLabel, outputs (names), encodeMs, skipped. */
    Q_PROPERTY(QVariantList encodes READ encodes NOTIFY statusChanged)
    Q_PROPERTY(bool streaming READ streaming NOTIFY statusChanged)
    Q_PROPERTY(bool recording READ recording NOTIFY statusChanged)
    /* The program is a camera of this computer for other programs. */
    Q_PROPERTY(bool virtualCamera READ virtualCamera NOTIFY statusChanged)
    /* The playback device the camera's sound also plays on; empty: none. */
    Q_PROPERTY(QString virtualCameraOutput READ virtualCameraOutput WRITE setVirtualCameraOutput NOTIFY monitorsChanged)
    /* Every recording that runs is on hold. */
    Q_PROPERTY(bool recordingPaused READ recordingPaused NOTIFY statusChanged)
    /* Some output that Go Live starts is running. */
    Q_PROPERTY(bool live READ live NOTIFY statusChanged)
    Q_PROPERTY(QString liveTime READ liveTime NOTIFY statusChanged)
    /* The worst connection of the Go Live streams that run: 4 excellent,
     * 3 good, 2 fair, 1 poor, 0 no connection, -1 none runs or not known. */
    Q_PROPERTY(int connectionQuality READ connectionQuality NOTIFY statusChanged)
    /* The mixer: every source with sound that is in the program or the
     * preview, and the global audio sources: [{id, source, kind, name, icon,
     * volumeDb, muted, monitor, monitorFeedback, offsetMs, active (in the
     * program: heard in the outputs), preview, global, filterCount}]. */
    Q_PROPERTY(QVariantList channels READ channels NOTIFY channelsChanged)
    /* Loudness of the master (EBU R 128): {momentary, shortTerm, integrated} in LUFS. */
    Q_PROPERTY(QVariantMap loudness READ loudness NOTIFY statusChanged)
    /* Channel id -> "Capturing", "Device not found"... */
    Q_PROPERTY(QVariantMap channelStatus READ channelStatus NOTIFY statusChanged)
    /* Channel id to true where the sound itself has one channel. */
    Q_PROPERTY(QVariantMap monoSounds READ monoSounds NOTIFY statusChanged)
    /* Channel id (and "master") -> [left, right] peak in dBFS since the last update. */
    Q_PROPERTY(QVariantMap levels READ levels NOTIFY levelsChanged)
    /* Audio monitoring: the playback device monitored channels play on (""
     * is the system default), and how it is doing ("" while nothing is
     * monitored, "Monitoring", "Device not found"...). */
    /* The monitoring devices, the main one first: [{id, name, device}]. */
    Q_PROPERTY(QVariantList monitors READ monitors NOTIFY monitorsChanged)
    Q_PROPERTY(QString monitorStatus READ monitorStatus NOTIFY statusChanged)
    /* False while a monitoring device in use does not play. */
    Q_PROPERTY(bool monitorOk READ monitorOk NOTIFY statusChanged)
    /* Monitoring the master mix (all channels, as the outputs hear them),
     * and the preview scene's titles in studio mode. Kept with the profile. */
    Q_PROPERTY(bool monitorMaster READ monitorMaster WRITE setMonitorMaster NOTIFY channelsChanged)
    /* The master volume in dB (-60 to +12), on everything the outputs hear;
     * kept with the profile. Its own signal: the mixer's strips are not
     * rebuilt while it moves. */
    Q_PROPERTY(double masterVolumeDb READ masterVolumeDb WRITE setMasterVolumeDb NOTIFY masterVolumeChanged)
    /* How many filters the master has; they are EngineController's
     * filters("audio:master"), kept with the profile. */
    Q_PROPERTY(int masterFilterCount READ masterFilterCount NOTIFY masterFiltersChanged)
    Q_PROPERTY(bool monitorPreview READ monitorPreview WRITE setMonitorPreview NOTIFY channelsChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)
    /* { name, progress, waiting, next: [names], stopping } of what is being
     * remuxed; empty when nothing is. */
    Q_PROPERTY(QVariantMap remuxing READ remuxing NOTIFY remuxingChanged)

public:
    explicit OutputController(QObject *parent = nullptr);
    ~OutputController() override;
    static OutputController *create(QQmlEngine *, QJSEngine *);

    QVariantList outputs() const;
    QVariantMap status() const;
    QVariantList encodes() const;
    bool streaming() const;
    bool recording() const;
    bool recordingPaused() const;
    bool virtualCamera() const;
    bool live() const;
    QString liveTime() const;
    int connectionQuality() const;
    QVariantList channels() const;
    QVariantMap channelStatus() const;
    QVariantMap monoSounds() const;
    QVariantMap loudness() const;
    /* Resets the master's integrated loudness, and every track's. */
    Q_INVOKABLE void resetLoudness();
    /* A track's loudness (1..6): {momentary, shortTerm, integrated}. */
    Q_INVOKABLE QVariantMap trackLoudness(int track) const;
    QVariantMap levels() const { return m_levels; }
    QString monitorDevice() const { return m_monitors.front().device; }
    QVariantList monitors() const;
    Q_INVOKABLE void addMonitor();
    Q_INVOKABLE void removeMonitor(const QString &monitor);
    Q_INVOKABLE void setMonitorOutput(const QString &monitor, const QString &device);
    Q_INVOKABLE void renameMonitor(const QString &monitor, const QString &name);
    /* A source is heard on this monitoring device, or not. */
    Q_INVOKABLE void setChannelMonitorOn(const QString &id, const QString &monitor, bool on);
    bool monitorMaster() const { return m_monitorMaster; }
    void setMonitorMaster(bool on);
    QString virtualCameraOutput() const { return m_virtualCameraOutput; }
    void setVirtualCameraOutput(const QString &device);
    double masterVolumeDb() const { return m_masterVolumeDb; }
    void setMasterVolumeDb(double db);
    int masterFilterCount() const { return int(m_masterFilters.size()); }
    const std::vector<flux::broadcaster::media::AudioFilterSpec> &masterFilters() const { return m_masterFilters; }
    /* live: a slider being dragged, not saved yet. */
    void setMasterFilters(std::vector<flux::broadcaster::media::AudioFilterSpec> filters, bool live);
    bool monitorPreview() const { return m_monitorPreview; }
    void setMonitorPreview(bool on);
    QString monitorStatus() const;
    bool monitorOk() const;
    /* The running controller (QML makes one). */
    static OutputController *instance();
    /* A stream key as profiles keep it (DPAPI, this Windows user only). */
    static QString protectSecret(const QString &text);
    Q_INVOKABLE bool anyActive() const;
    /* The longest-running output of a kind (stream, record); -1 when none runs. */
    double elapsedSeconds(const QString &kind) const;
    /* Profiles: saves this profile's settings, or loads the current one's
     * (Workspace switched profile) after every output stopped. */
    void saveNow();
    void reloadProfile();
    QString lastError() const { return m_lastError; }

    /* kind: stream, record, replay. Returns the new output's id. */
    Q_INVOKABLE QString addOutput(const QString &kind);
    Q_INVOKABLE void removeOutput(const QString &id);
    Q_INVOKABLE void toggleOutput(const QString &id);
    /* Starts every output marked for Go Live, or stops them when some run. */
    Q_INVOKABLE void toggleLive();
    /* Starts every output of a kind (record, replay), or stops them when some run. */
    Q_INVOKABLE void toggleKind(const QString &kind);
    Q_INVOKABLE void stopAll();
    Q_INVOKABLE void setVirtualCamera(bool on);
    Q_INVOKABLE void toggleVirtualCamera() { setVirtualCamera(!virtualCamera()); }
    /* Puts every recording on hold, or lets them go on. */
    Q_INVOKABLE void setRecordingPaused(bool paused);
    Q_INVOKABLE void toggleRecordingPause() { setRecordingPaused(!recordingPaused()); }
    /* The same for one recording output. */
    Q_INVOKABLE void toggleOutputPause(const QString &id);
    Q_INVOKABLE void saveReplay(const QString &id);
    /* One output's hotkeys, kept with it in the profile. */
    Q_INVOKABLE void setOutputHotkeys(const QString &id, const QString &action, const QStringList &keys);
    /* For the remote API: starts or stops one output; "" when done, else why not. */
    QString setOutputActive(const QString &id, bool active);
    bool outputActive(const QString &id) const;
    /* Every channel, whether or not a scene on air shows it (the mixer
     * lists only those): as `channels`. */
    Q_INVOKABLE QVariantList allChannels() const;
    /* The mixer's strips: those with sound, and with visibleOnly those of
     * the sources on the program or in the preview (and the global ones). */
    Q_INVOKABLE QVariantList channelsFor(bool visibleOnly) const;
    /* The window of a VST3 filter (target "audio:<source>", its _uid);
     * false: the plugin has none or could not be started. */
    Q_INVOKABLE bool openVstEditor(const QString &target, double uid, const QString &title);

    /* Keys as in `outputs`. Encoder settings apply the next time the output starts. */
    Q_INVOKABLE void setOutputSetting(const QString &id, const QString &key, const QVariant &value);
    /* The video encoders of this computer, one entry for each on each GPU:
     * [{id: "nvenc" | "mf" | "x264", gpu: name ("" for x264), codecs}]. */
    Q_INVOKABLE QVariantList encoderChoices() const;
    /* Copies an encoding profile (EncodingProfiles) into the output. */
    Q_INVOKABLE void applyProfile(const QString &id, const QString &profile);
    /* Keeps the output's encoder settings as a profile of the user's;
     * returns its id. */
    Q_INVOKABLE QString saveProfile(const QString &id, const QString &name);
    /* What a measured upload speed can carry, for the Go Live streams that
     * run at once: {streams, budgetKbps, profiles: [{id, name, summary,
     * needsFps}]}. */
    /* planned {width, height, fps, server}: for one stream not made yet. */
    Q_INVOKABLE QVariantMap suggestProfiles(double uploadKbps, const QVariantMap &planned = {}) const;
    /* The profile to every stream output that starts with Go Live; how many
     * got it (running ones use it from their next start). */
    Q_INVOKABLE int applyProfileToStreams(const QString &profile);
    /* Stream key, SRT stream id or WHIP bearer token. */
    Q_INVOKABLE void setOutputSecret(const QString &id, const QString &secret);
    Q_INVOKABLE void openOutputFolder(const QString &id) const;
    /* MKV (or other) recordings into MP4 files beside them, without encoding
     * again. remuxed or lastError follows for each. */
    Q_INVOKABLE void remuxFiles(const QList<QUrl> &files);
    QVariantMap remuxing() const;
    /* The one being remuxed and those that wait. */
    Q_INVOKABLE void cancelRemux();
    /* What an output's file name template would give now. */
    Q_INVOKABLE QString fileNamePreview(const QString &id, const QString &pattern) const;

    /* Audio devices: kind desktop (playback devices) or input; device "" is
     * the default. */
    Q_INVOKABLE QVariantList audioDevices(const QString &kind) const;
    /* Channels are the sources' sound (EngineController); these change a
     * channel's mixer settings, kept with its source in the collection. */
    Q_INVOKABLE void setChannelVolume(const QString &id, double db);
    /* Sync offset, milliseconds: the channel is heard this much later. */
    Q_INVOKABLE void setChannelOffset(const QString &id, double ms);
    /* The tracks (1..6) a channel goes to, as a bit mask (bit 0: track 1). */
    Q_INVOKABLE void setChannelTracks(const QString &id, int mask);
    Q_INVOKABLE void setChannelMuted(const QString &id, bool muted);
    /* Mono: both sides carry the mean of the two. Pan: -100 (left) to 100
     * (right); turns the other side down. */
    Q_INVOKABLE void setChannelMono(const QString &id, bool mono);
    Q_INVOKABLE void setChannelPan(const QString &id, double pan);
    Q_INVOKABLE void setChannelHidden(const QString &id, bool hidden);
    /* mode: off, only (monitor only, not in the outputs), both (monitor and output). */
    Q_INVOKABLE void setChannelMonitor(const QString &id, const QString &mode);

signals:
    void masterVolumeChanged();
    void masterFiltersChanged();
    void remuxed(const QString &path);
    void remuxingChanged();
    void outputsChanged();
    void statusChanged();
    void channelsChanged();
    void monitorsChanged();
    void levelsChanged();
    void lastErrorChanged();

private:
    struct Output {
        QString id;
        QString name;
        QString kind = QStringLiteral("stream"); /* stream, record, replay */
        bool goLive = true;
        bool enabled = true;        /* off: nothing starts it */
        bool downstreamKeys = true; /* off: a clean feed, without the keyer */
        QVariantMap hotkeys;        /* action (start, stop, save) -> key list */
        /* Stream */
        QString protocol = QStringLiteral("rtmp"); /* rtmp, srt, whip */
        QString server;
        QString secret;
        /* Record and replay */
        QString folder;
        QString format = QStringLiteral("mkv"); /* mkv, mp4, hls */
        double replaySeconds = 30;
        /* Feed and encoder */
        QString feed = QStringLiteral("canvas:0");
        int width = 0, height = 0; /* 0: the feed's own size */
        QString codec = QStringLiteral("h264");
        QString color = QStringLiteral("sdr"); /* sdr, sdr10, pq, hlg */
        QString rateControl = QStringLiteral("cbr");
        int bitrate = 6000;
        int cq = 20;
        int preset = 5;
        double keyframeSeconds = 2.0;
        QString encoder = QStringLiteral("auto"); /* auto, nvenc, mf, x264 */
        QString gpu;                              /* "": the one that renders */
        int audioBitrate = 160;
        /* The mixer tracks it carries (bit n: track n + 1), an audio
         * stream each. */
        int audioTracks = 1;
        /* Recording and replay files: see file-name.h. "": the default. */
        QString fileName;
        int splitMinutes = 0, splitMegabytes = 0; /* 0: one file */
        bool remux = false;                       /* MKV to MP4 afterwards */
        int delaySeconds = 0;                     /* streams */
        std::shared_ptr<FileNamer> namer;         /* while it records */

        QString profile;   /* the encoding profile last chosen */
        QString path;      /* the file being recorded */
        QString lastError; /* surfaced once */
    };

    /* A source's sound in the mixer; id is the source id. */
    struct Channel {
        QString id;
        QString kind; /* source kind id */
        QString device;
        QString name;
        QString icon;
        bool global = false;
        bool inProgram = false;
        bool inPreview = false;
        double volumeDb = 0;
        bool muted = false;
        QString monitor = QStringLiteral("off"); /* off, only, both */
        QString monitorOn; /* monitoring device ids; empty: the first */
        double offsetMs = 0;
        std::uint32_t tracks = flux::broadcaster::media::kAllAudioTracks;
        bool mono = false;
        double pan = 0; /* -100..100 */
        bool hidden = false; /* kept out of the mixer; heard all the same */
        std::vector<flux::broadcaster::media::AudioFilterSpec> filterSpecs;
        std::shared_ptr<flux::broadcaster::media::AudioFilterChain> filters;
        std::shared_ptr<flux::broadcaster::media::AudioInput> input;
        std::shared_ptr<flux::broadcaster::media::AudioPresence> presence;
    };
    /* pollStatus: when each channel's input last brought samples. */
    struct InputWatch {
        const void *input = nullptr;
        std::uint64_t frames = 0;
        double since = 0;
        bool reported = false;
    };
    std::map<QString, InputWatch> m_inputWatch;
    /* One run of an output, from its start to its stop. */
    struct Run {
        double since = 0; /* media::now_seconds() */
        double congestion = 0, droppedAt = -1e9, reconnectedAt = -1e9;
        std::uint64_t dropped = 0;
        std::uint32_t reconnects = 0;
        int quality = -1;
        double poorSince = -1;
    };
    std::map<QString, Run> m_runs;
    double runningSeconds(const QString &id) const;
    void watchRun(const Output &output, const flux::broadcaster::media::OutputStatus &status);
    struct Monitor {
        QString id;     /* "mon1", ... */
        QString name;
        QString device; /* a playback endpoint; empty: the default */
    };
    /* Where a channel may be heard (desktop audio never on its own device). */
    flux::broadcaster::media::MonitorRoute monitorRoute(const Channel &channel) const;
    /* Desktop audio with nowhere to be heard but its own device. */
    bool monitorFeedback(const Channel &channel) const;
    /* The ids of the monitoring devices a channel asks for. */
    QStringList monitorIds(const Channel &channel) const;

    QString settingsPath() const;
    void load(bool switched = false); /* switched: another profile, not the start */
    void loadVersion1(const QJsonObject &root);
    void save();
    void scheduleSave();
    void applyChannels();
    /* Profiles from before audio sources kept channels; they move into the
     * scene collection as global audio sources. */
    void adoptLegacyChannels(const QJsonArray &channels, bool firstRun);
    void setError(const QString &error);
    void updateLevels();
    void pollStatus();
    void keepVstStates();
    void setMasterFilterState(std::uint64_t uid, const std::string &state);
    int m_vstPolls = 0;
    Output *find(const QString &id);
    const Output *find(const QString &id) const;
    Output makeOutput(const QString &kind);
    bool startOutput(Output &output);
    void remux(const QString &path);
    /* The values of the {names} of a file name template. */
    QHash<QString, QString> fileNameValues(const Output &output) const;
    static QString filePattern(const Output &output);
    /* The size of what the output shows, {0, 0} when unknown. */
    std::pair<int, int> sourceSize(const Output &output) const;
    static void copyProfile(Output &output, const flux::broadcaster::media::EncodingProfile &profile,
                            const std::pair<int, int> &source);
    static int canvasFps();
    /* A new canvas rate: outputs still as their chosen profile made them get
     * its bitrate for that rate. */
    void followCanvasRate();
    static flux::broadcaster::media::EncodingSettings encodingSettings(const Output &output);
    /* The profile the output's settings are: the one last chosen if they
     * still are, else the first that fits; "" when none does. */
    QString profileOf(const Output &output, const std::vector<flux::broadcaster::media::EncodingProfile> &profiles) const;
    QVariantList channelList(bool all, bool visibleOnly = true) const;
    QString stateName(const flux::broadcaster::media::OutputStatus &status) const;
    QString targetText(const Output &output) const;

    std::unique_ptr<flux::broadcaster::media::OutputManager> m_manager;
    QString m_defaultFolder;

    std::vector<Output> m_outputs;
    int m_nextOutput = 1;

    std::vector<Channel> m_channels;
    /* Those the mixer does not show, for having no sound (yet). */
    QStringList m_silent;
    QVariantMap m_levels;
    std::vector<Monitor> m_monitors{Monitor{QStringLiteral("mon1"), QString(), QString()}};
    bool m_monitorMaster = false;
    QString m_virtualCameraOutput;
    double m_masterVolumeDb = 0.0;
    std::vector<flux::broadcaster::media::AudioFilterSpec> m_masterFilters;
    bool m_monitorPreview = false;
    std::array<std::shared_ptr<flux::broadcaster::media::AudioMonitor>, flux::broadcaster::media::kMonitorBuses>
        m_openMonitors;
    QString m_lastError;

    QThreadPool m_remuxPool; /* one at a time */
    struct Remux {
        QString name;
        std::atomic<double> progress{0};
        std::atomic<bool> stop{false};
    };
    QList<std::shared_ptr<Remux>> m_remuxes; /* the first is at work */
    QTimer m_remuxTick;
    QTimer m_statusTimer;
    QTimer m_levelTimer;
    QTimer m_saveTimer;
    QTimer m_channelTimer;
};
