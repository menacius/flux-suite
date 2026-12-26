#pragma once

/* The teleprompter: its script, look and playback (the OBS O-Prompter plugin,
 * built in). The text and where it stopped are the scene collection's; the
 * settings are the app's, in teleprompter.json in the data folder.
 *
 * The text is laid out once, in a frame 1080 high and as wide as the shape of
 * the display it goes to, so the sizes and speed are "at 1080p" and the
 * display, the dock's preview and the settings show the same lines
 * (PrompterView.qml draws `blocks` and scales the frame to itself). Which
 * display shows it is Settings → Projectors (Screens.qml). */

#include "engine/teleprompter.h"

#include <QElapsedTimer>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

class TeleprompterRemote;

class Teleprompter : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(QString title READ title WRITE setTitle NOTIFY scriptChanged)
    Q_PROPERTY(QString script READ script WRITE setScript NOTIFY scriptChanged)
    /* The settings (see defaults() in the source), written with setValue(). */
    Q_PROPERTY(QVariantMap values READ values NOTIFY settingsChanged)

    /* "playing", "paused" or "stopped". */
    Q_PROPERTY(QString state READ state NOTIFY stateChanged)
    Q_PROPERTY(bool playing READ playing NOTIFY stateChanged)
    /* Paused because the watched microphone is off. */
    Q_PROPERTY(bool micHolding READ micHolding NOTIFY stateChanged)
    Q_PROPERTY(double speed READ speed NOTIFY settingsChanged)
    Q_PROPERTY(double position READ position NOTIFY positionChanged)
    Q_PROPERTY(double progress READ progress NOTIFY positionChanged)
    /* "M:SS" gone and left at the current speed; "–" without one. */
    Q_PROPERTY(QString elapsedText READ elapsedText NOTIFY positionChanged)
    Q_PROPERTY(QString remainingText READ remainingText NOTIFY positionChanged)

    /* The layout: [{text, y, height}], markers [{name, position, at (0–1)}],
     * the frame and the height of one line, all in frame pixels. */
    Q_PROPERTY(QVariantList blocks READ blocks NOTIFY layoutChanged)
    Q_PROPERTY(QVariantList markers READ markers NOTIFY layoutChanged)
    Q_PROPERTY(int frameWidth READ frameWidth NOTIFY layoutChanged)
    Q_PROPERTY(int frameHeight READ frameHeight CONSTANT)
    Q_PROPERTY(double linePx READ linePx NOTIFY layoutChanged)
    /* The display's width over its height; the frame follows it. */
    Q_PROPERTY(double aspect READ aspect WRITE setAspect NOTIFY layoutChanged)

    /* What happened last to a file or an address. */
    Q_PROPERTY(QString message READ message NOTIFY messageChanged)
    Q_PROPERTY(QString remoteStatus READ remoteStatus NOTIFY remoteChanged)

public:
    static constexpr int kFrameHeight = 1080;

    explicit Teleprompter(QObject *parent = nullptr);
    /* The interface's, once it has made it; else null. */
    static Teleprompter *instance() { return s_instance; }
    ~Teleprompter() override;

    QString title() const { return m_title; }
    QString script() const { return m_script; }
    void setTitle(const QString &title);
    void setScript(const QString &script);
    QVariantMap values() const;
    Q_INVOKABLE void setValue(const QString &key, const QVariant &value);

    QString state() const;
    bool playing() const { return m_state == State::Playing; }
    bool micHolding() const { return m_gate.holding(); }
    double speed() const { return values().value(QStringLiteral("speed")).toDouble(); }
    double position() const { return m_position; }
    double progress() const { return m_length > 0 ? m_position / m_length : 0; }
    QString elapsedText() const;
    QString remainingText() const;

    QVariantList blocks() const { return m_blocks; }
    QVariantList markers() const { return m_markers; }
    int frameWidth() const { return int(kFrameHeight * m_aspect + 0.5); }
    int frameHeight() const { return kFrameHeight; }
    double linePx() const { return m_linePx; }
    double aspect() const { return m_aspect; }
    void setAspect(double aspect);

    QString message() const { return m_message; }
    QString remoteStatus() const;
    QString token() const { return values().value(QStringLiteral("remoteToken")).toString(); }

    Q_INVOKABLE void play();
    Q_INVOKABLE void pause();
    Q_INVOKABLE void playPause();
    Q_INVOKABLE void stop();
    Q_INVOKABLE void restart();
    Q_INVOKABLE void top();
    Q_INVOKABLE void nextMarker();
    Q_INVOKABLE void previousMarker();
    Q_INVOKABLE void seek(double fraction);
    Q_INVOKABLE void scrollBy(double pixels);
    Q_INVOKABLE void changeSpeed(double delta);
    Q_INVOKABLE void changeFontSize(int delta);
    /* Scrolling by hand at a multiple of the speed (the remote's jog). */
    void setJog(double multiplier);
    /* Moves the text on by the time passed; a window on screen calls it every
     * frame, so it moves with the display's own refresh. */
    Q_INVOKABLE void advance();

    Q_INVOKABLE void importFile(const QUrl &file);
    Q_INVOKABLE void exportFile(const QUrl &file);
    /* A plain text address; an Etherpad pad's gets /export/txt. */
    Q_INVOKABLE void loadUrl(const QString &address);
    Q_INVOKABLE void newRemoteToken();
    /* The names of the audio inputs, for the microphone pause. */
    Q_INVOKABLE QStringList audioInputs() const;

signals:
    void scriptChanged();
    void settingsChanged();
    void stateChanged();
    void positionChanged();
    void layoutChanged();
    void messageChanged();
    void remoteChanged();

private:
    static QPointer<Teleprompter> s_instance;
    enum class State { Stopped, Paused, Playing };

    void load();
    void save();
    /* To and from the scene collection. */
    void storeText(bool write);
    void adoptText();
    void relayout();
    void moveTo(double position);
    void setState(State state);
    void start();
    void checkMic();
    void applyRemote();
    void say(const QString &message);
    void useText(const QString &title, const QString &text);

    QString m_title;
    QString m_script;
    QJsonObject m_values; /* only what differs from the defaults */
    State m_state = State::Stopped;
    double m_position = 0;
    double m_length = 0; /* how far the text scrolls */
    double m_jog = 0;
    double m_aspect = 16.0 / 9.0;
    double m_linePx = 0;
    bool m_laidOut = false;
    QVariantList m_blocks;
    QVariantList m_markers;
    std::vector<double> m_markerPositions;
    QString m_message;
    QElapsedTimer m_clock;
    qint64 m_last = 0;
    QTimer m_tick;
    QTimer m_layoutTimer;
    QTimer m_saveTimer;
    QTimer m_micTimer;
    flux::broadcaster::teleprompter::MicGate m_gate;
    QNetworkAccessManager m_network;
    TeleprompterRemote *m_remote = nullptr;
};
