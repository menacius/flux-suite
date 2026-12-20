#pragma once

/* Hotkeys as OBS has them: they work while another program has the focus,
 * an action may have several combinations, and a press and its release are
 * both reported (push-to-talk).
 *
 * This only turns keys into ids. What the ids are, what they do and where
 * their combinations are kept is qml/HotkeyActions.qml.
 *
 * A thread samples the keyboard and the extra mouse buttons; matching is on
 * the interface thread. A combination is "Ctrl+Alt+Shift+Meta+<key>" (any
 * of the modifiers), or modifiers alone ("Ctrl+Shift"); the modifiers held
 * must be exactly those. Keys are not taken from other programs; in this
 * program a key that triggers a hotkey does not also reach the control that
 * has the focus. */

#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QWindow>
#include <QtQml/qqmlregistration.h>

#include <bitset>
#include <thread>
#include <vector>

class Hotkeys : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    /* Waiting for the user to press a combination; no hotkey fires. */
    Q_PROPERTY(bool capturing READ capturing NOTIFY capturingChanged)
    /* The window that has to be active for combinations that are not
     * `anywhere`. */
    Q_PROPERTY(QWindow *mainWindow MEMBER m_mainWindow NOTIFY mainWindowChanged)

public:
    explicit Hotkeys(QObject *parent = nullptr);
    ~Hotkeys() override;

    bool capturing() const { return m_capturing; }

    /* Every action that can fire now: [{id, keys: [combination], anywhere}]. */
    Q_INVOKABLE void setTable(const QVariantList &actions);
    /* The next combination pressed arrives as captured(); Esc: "". */
    Q_INVOKABLE void startCapture();
    Q_INVOKABLE void cancelCapture();

    bool eventFilter(QObject *watched, QEvent *event) override;

signals:
    void pressed(const QString &id);
    void released(const QString &id);
    void captured(const QString &combination);
    void capturingChanged();
    void mainWindowChanged();

private:
    using Keys = std::bitset<256>;
    struct Binding {
        QString id;
        int key = 0;      /* virtual key; 0: modifiers alone */
        int modifiers = 0;
        bool anywhere = true;
        bool down = false;
    };

    void sample(const Keys &keys);
    void capture(const Keys &keys);
    void finishCapture(const QString &combination);
    bool allowed(const Binding &binding) const;

    std::vector<Binding> m_bindings;
    Keys m_keys;
    bool m_haveKeys = false;
    bool m_capturing = false;
    int m_captureModifiers = 0; /* held while capturing, for modifiers alone */
    QPointer<QWindow> m_mainWindow;
    std::jthread m_thread; /* last: stops before the rest goes */
};
