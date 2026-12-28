#include "hotkeys.h"

#include "app-settings.h"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QWindow>
#include <QInputMethodQueryEvent>
#include <QKeyEvent>
#include <QMetaObject>

#include <algorithm>
#include <chrono>

#include <windows.h>

namespace {

constexpr int kCtrl = 1, kAlt = 2, kShift = 4, kMeta = 8;

struct KeyName {
    const char *name;
    int key;
};

/* The first name of a key is the one written. */
constexpr KeyName kKeys[] = {
    {"Space", VK_SPACE},       {"Return", VK_RETURN},     {"Enter", VK_RETURN},
    {"Tab", VK_TAB},           {"Esc", VK_ESCAPE},        {"Backspace", VK_BACK},
    {"Ins", VK_INSERT},        {"Del", VK_DELETE},        {"Home", VK_HOME},
    {"End", VK_END},           {"PgUp", VK_PRIOR},        {"PgDown", VK_NEXT},
    {"Left", VK_LEFT},         {"Right", VK_RIGHT},       {"Up", VK_UP},
    {"Down", VK_DOWN},         {"Pause", VK_PAUSE},       {"CapsLock", VK_CAPITAL},
    {"ScrollLock", VK_SCROLL}, {"NumLock", VK_NUMLOCK},   {"Print", VK_SNAPSHOT},
    {"=", VK_OEM_PLUS},        {"-", VK_OEM_MINUS},       {",", VK_OEM_COMMA},
    {".", VK_OEM_PERIOD},      {";", VK_OEM_1},           {"/", VK_OEM_2},
    {"`", VK_OEM_3},           {"[", VK_OEM_4},           {"\\", VK_OEM_5},
    {"]", VK_OEM_6},           {"'", VK_OEM_7},           {"<", VK_OEM_102},
    {"NumPlus", VK_ADD},       {"NumMinus", VK_SUBTRACT}, {"NumMultiply", VK_MULTIPLY},
    {"NumDivide", VK_DIVIDE},  {"NumDecimal", VK_DECIMAL},
    {"Mouse3", VK_MBUTTON},    {"Mouse4", VK_XBUTTON1},   {"Mouse5", VK_XBUTTON2},
    {"MediaPlay", VK_MEDIA_PLAY_PAUSE},                   {"MediaStop", VK_MEDIA_STOP},
    {"MediaNext", VK_MEDIA_NEXT_TRACK},                   {"MediaPrevious", VK_MEDIA_PREV_TRACK},
};

QString key_name(int key)
{
    if ((key >= 'A' && key <= 'Z') || (key >= '0' && key <= '9'))
        return QString(QLatin1Char(char(key)));
    if (key >= VK_F1 && key <= VK_F24)
        return QStringLiteral("F%1").arg(key - VK_F1 + 1);
    if (key >= VK_NUMPAD0 && key <= VK_NUMPAD9)
        return QStringLiteral("Num%1").arg(key - VK_NUMPAD0);
    for (const KeyName &entry : kKeys)
        if (entry.key == key)
            return QString::fromLatin1(entry.name);
    return {};
}

int key_code(const QString &name)
{
    for (int key = 1; key < 256; ++key)
        if (key_name(key).compare(name, Qt::CaseInsensitive) == 0)
            return key;
    for (const KeyName &entry : kKeys)
        if (name.compare(QLatin1String(entry.name), Qt::CaseInsensitive) == 0)
            return entry.key;
    return 0;
}

struct Modifier {
    const char *name;
    int bit;
};
constexpr Modifier kModifiers[] = {{"Ctrl", kCtrl}, {"Alt", kAlt}, {"Shift", kShift}, {"Meta", kMeta}};

QString modifier_text(int modifiers)
{
    QStringList parts;
    for (const Modifier &m : kModifiers)
        if (modifiers & m.bit)
            parts << QString::fromLatin1(m.name);
    return parts.join(QLatin1Char('+'));
}

bool parse(const QString &combination, int &key, int &modifiers)
{
    key = modifiers = 0;
    for (const QString &part : combination.split(QLatin1Char('+'), Qt::SkipEmptyParts)) {
        const auto m = std::find_if(std::begin(kModifiers), std::end(kModifiers), [&part](const Modifier &entry) {
            return part.compare(QLatin1String(entry.name), Qt::CaseInsensitive) == 0;
        });
        if (m != std::end(kModifiers))
            modifiers |= m->bit;
        else if (!(key = key_code(part)))
            return false;
    }
    return key || modifiers;
}

template <typename Keys>
int held_modifiers(const Keys &keys)
{
    return (keys[VK_CONTROL] ? kCtrl : 0) | (keys[VK_MENU] ? kAlt : 0) | (keys[VK_SHIFT] ? kShift : 0) |
           (keys[VK_LWIN] || keys[VK_RWIN] ? kMeta : 0);
}

bool is_modifier(int key)
{
    return key == VK_SHIFT || key == VK_CONTROL || key == VK_MENU || (key >= VK_LSHIFT && key <= VK_RMENU) ||
           key == VK_LWIN || key == VK_RWIN;
}

/* A text field has the focus: it gets the keys that write. */
bool typing()
{
    QObject *focus = QGuiApplication::focusObject();
    if (!focus)
        return false;
    QInputMethodQueryEvent query(Qt::ImEnabled);
    QCoreApplication::sendEvent(focus, &query);
    return query.value(Qt::ImEnabled).toBool();
}

bool writes(int key, int modifiers)
{
    return !(modifiers & (kCtrl | kAlt | kMeta)) && !(key >= VK_F1 && key <= VK_F24) &&
           !(key >= VK_MBUTTON && key <= VK_XBUTTON2);
}

} // namespace

Hotkeys::Hotkeys(QObject *parent) : QObject(parent)
{
    qApp->installEventFilter(this);
    updateWatched();
    /* Only the keys that matter are read: each read is a call into the
     * kernel, and all 255 of them every 10 ms cost the CPU for nothing. */
    m_thread = std::jthread([this](std::stop_token stop) {
        Keys last, lastWatched;
        bool first = true;
        while (!stop.stop_requested()) {
            Keys watched;
            if (m_watchAll.load()) {
                watched.set();
                watched.reset(0);
            } else {
                std::lock_guard lock(m_watchMutex);
                watched = m_watched;
            }
            Keys keys;
            for (int key = 1; key < 256; ++key)
                if (watched[std::size_t(key)])
                    keys[std::size_t(key)] = (GetAsyncKeyState(key) & 0x8000) != 0;
            if (first || keys != last || watched != lastWatched) {
                QMetaObject::invokeMethod(this, [this, keys, watched] { sample(keys, watched); },
                                          Qt::QueuedConnection);
                last = keys;
                lastWatched = watched;
                first = false;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    });
}

void Hotkeys::updateWatched()
{
    Keys watched;
    for (const int key : {VK_CONTROL, VK_MENU, VK_SHIFT, VK_LWIN, VK_RWIN})
        watched.set(std::size_t(key));
    for (const Binding &binding : m_bindings)
        if (binding.key > 0 && binding.key < 256)
            watched.set(std::size_t(binding.key));
    std::lock_guard lock(m_watchMutex);
    m_watched = watched;
}

Hotkeys::~Hotkeys()
{
    m_thread.request_stop();
    m_thread.join();
}

void Hotkeys::setTable(const QVariantList &actions)
{
    std::vector<Binding> bindings;
    for (const QVariant &entry : actions) {
        const QVariantMap action = entry.toMap();
        for (const QString &combination : action.value(QStringLiteral("keys")).toStringList()) {
            Binding binding;
            if (!parse(combination, binding.key, binding.modifiers))
                continue;
            binding.id = action.value(QStringLiteral("id")).toString();
            binding.anywhere = action.value(QStringLiteral("anywhere")).toBool();
            /* Held through a rebuild: it stays held, so its release still comes. */
            binding.down = std::any_of(m_bindings.begin(), m_bindings.end(), [&binding](const Binding &old) {
                return old.down && old.id == binding.id && old.key == binding.key &&
                       old.modifiers == binding.modifiers;
            });
            bindings.push_back(binding);
        }
    }
    /* A held action that is gone is let go. */
    QStringList gone;
    for (const Binding &old : m_bindings)
        if (old.down && std::none_of(bindings.begin(), bindings.end(), [&old](const Binding &b) {
                return b.down && b.id == old.id;
            }))
            gone << old.id;
    m_bindings = std::move(bindings);
    updateWatched();
    for (const QString &id : std::as_const(gone))
        emit released(id);
}

void Hotkeys::startCapture()
{
    m_captureModifiers = 0;
    m_watchAll.store(true);
    if (!m_capturing) {
        m_capturing = true;
        emit capturingChanged();
    }
}

void Hotkeys::cancelCapture()
{
    m_watchAll.store(false);
    if (m_capturing) {
        m_capturing = false;
        emit capturingChanged();
    }
}

void Hotkeys::finishCapture(const QString &combination)
{
    cancelCapture();
    emit captured(combination);
}

void Hotkeys::capture(const Keys &keys)
{
    /* What is typed into other programs is not taken. */
    if (!QGuiApplication::focusWindow())
        return;
    const int modifiers = held_modifiers(keys);
    for (int key = 1; key < 256; ++key) {
        if (!keys[std::size_t(key)] || m_keys[std::size_t(key)] || is_modifier(key))
            continue;
        const QString name = key_name(key);
        if (name.isEmpty())
            continue;
        if (key == VK_ESCAPE && !modifiers)
            finishCapture(QString());
        else
            finishCapture(modifiers ? modifier_text(modifiers) + QLatin1Char('+') + name : name);
        return;
    }
    /* Modifiers pressed and let go with nothing else. */
    if (modifiers < m_captureModifiers) {
        finishCapture(modifier_text(m_captureModifiers));
        return;
    }
    m_captureModifiers = modifiers;
}

bool Hotkeys::allowed(const Binding &binding) const
{
    const bool focused = QGuiApplication::focusWindow() != nullptr;
    const QString mode = AppSettings::instance()->values().value(QStringLiteral("hotkeyFocus")).toString();
    if ((mode == QLatin1String("background") && !focused) || (mode == QLatin1String("focused") && focused))
        return false;
    /* A window of docks counts as the main one. */
    const QWindow *front = QGuiApplication::focusWindow();
    if (!binding.anywhere && !(m_mainWindow && m_mainWindow->isActive())
        && !(front && front->property("dockWindow").toBool()))
        return false;
    return !(focused && writes(binding.key, binding.modifiers) && typing());
}

void Hotkeys::sample(const Keys &keys, const Keys &watched)
{
    if (!m_haveKeys) {
        m_keys = keys;
        m_watchedBefore = watched;
        m_haveKeys = true;
        return;
    }
    /* A key read for the first time is taken as it is: held already, it is
     * not a press (a combination just captured, its key still down). */
    const Keys added = watched & ~m_watchedBefore;
    m_keys = (m_keys & ~added) | (keys & added);
    m_watchedBefore = watched;
    const int modifiers = held_modifiers(keys);
    QStringList down, up;
    for (Binding &binding : m_bindings) {
        const bool held = modifiers == binding.modifiers && (!binding.key || keys[std::size_t(binding.key)]);
        if (binding.down && !held) {
            binding.down = false;
            up << binding.id;
        } else if (!binding.down && held && !m_capturing) {
            /* On the key going down, not on a modifier let go around it. */
            const bool fresh = binding.key ? !m_keys[std::size_t(binding.key)]
                                           : held_modifiers(m_keys) != binding.modifiers;
            if (fresh && allowed(binding)) {
                binding.down = true;
                down << binding.id;
            }
        }
    }
    if (m_capturing)
        capture(keys);
    m_keys = keys;
    /* An action may rebuild the table. */
    for (const QString &id : std::as_const(up))
        emit released(id);
    for (const QString &id : std::as_const(down))
        emit pressed(id);
}

bool Hotkeys::eventFilter(QObject *watched, QEvent *event)
{
    const QEvent::Type type = event->type();
    /* The focused item is asked first whether it takes a shortcut's key. */
    if (type == QEvent::ShortcutOverride && m_capturing) {
        event->accept();
        return true;
    }
    if ((type != QEvent::KeyPress && type != QEvent::KeyRelease) || !watched->isWindowType())
        return false;
    if (m_capturing)
        return true;
    const auto *key = static_cast<const QKeyEvent *>(event);
    const Qt::KeyboardModifiers m = key->modifiers();
    const int modifiers = (m & Qt::ControlModifier ? kCtrl : 0) | (m & Qt::AltModifier ? kAlt : 0) |
                          (m & Qt::ShiftModifier ? kShift : 0) | (m & Qt::MetaModifier ? kMeta : 0);
    const int code = int(key->nativeVirtualKey());
    return std::any_of(m_bindings.begin(), m_bindings.end(), [&](const Binding &binding) {
        return binding.key == code && binding.modifiers == modifiers && allowed(binding);
    });
}
