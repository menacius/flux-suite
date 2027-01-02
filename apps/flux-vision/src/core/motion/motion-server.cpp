#include "motion-server.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QStandardPaths>

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <deque>
#include <set>

namespace flux::vision {

namespace {

constexpr int kProtocol = 1;
constexpr std::size_t kSlots = 32;

const wchar_t *wide(const QString &s) { return reinterpret_cast<const wchar_t *>(s.utf16()); }

QString stamp_of(const QString &path)
{
    const QFileInfo info(path);
    return QStringLiteral("%1 %2").arg(info.size()).arg(info.lastModified().toMSecsSinceEpoch());
}

QJsonObject failure(const QString &error) { return {{"ok", false}, {"error", error}}; }

} // namespace

struct MotionServer::Memory {
    explicit Memory(std::size_t bytes) : size(bytes)
    {
        static std::atomic<unsigned> count{0};
        name = QStringLiteral("flux-vision-%1-%2").arg(GetCurrentProcessId()).arg(++count);
        handle = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, DWORD(std::uint64_t(bytes) >> 32),
                                    DWORD(bytes), wide(name));
        if (handle)
            data = static_cast<std::uint8_t *>(MapViewOfFile(handle, FILE_MAP_ALL_ACCESS, 0, 0, bytes));
    }
    ~Memory()
    {
        if (data)
            UnmapViewOfFile(data);
        if (handle)
            CloseHandle(handle);
    }
    QString name;
    std::size_t size;
    HANDLE handle = nullptr;
    std::uint8_t *data = nullptr;
};

MotionServer::MotionServer(bool store, QString adapter) : m_store(store), m_adapter(std::move(adapter)) {}

MotionServer::~MotionServer()
{
    setArrived({});
    std::lock_guard start(m_startMutex);
    stop();
}

QString MotionServer::rendererPath()
{
    QStringList places{qEnvironmentVariable("FLUX_VISION_MOTION_RENDERER")};
    if (places.first().isEmpty())
        places = {QCoreApplication::applicationDirPath() + QStringLiteral("/../Flux Motion/flux-motion-renderer.exe"),
                  qEnvironmentVariable("ProgramFiles") + QStringLiteral("/Flux Suite/Flux Motion/flux-motion-renderer.exe")};
    for (const QString &place : std::as_const(places))
        if (QFileInfo(place).isFile())
            return QDir::toNativeSeparators(QDir::cleanPath(place));
    return {};
}

void MotionServer::setArrived(std::function<void()> arrived)
{
    std::lock_guard lock(m_mutex);
    m_arrived = std::move(arrived);
}

/* m_startMutex is held. */
void MotionServer::stop()
{
    {
        std::lock_guard write(m_writeMutex);
        if (m_stdin)
            CloseHandle(m_stdin);
        m_stdin = nullptr;
    }
    if (m_process && WaitForSingleObject(m_process, 5000) != WAIT_OBJECT_0)
        TerminateProcess(m_process, 1);
    if (m_reader.joinable())
        m_reader.join();
    if (m_process)
        CloseHandle(m_process);
    if (m_job)
        CloseHandle(m_job);
    m_process = m_job = nullptr;
}

bool MotionServer::start()
{
    std::lock_guard start(m_startMutex);
    {
        std::unique_lock lock(m_mutex);
        if (m_running && m_ready)
            return true;
        if (m_failures >= 3)
            return false;
    }
    stop();
    const QString renderer = rendererPath();
    if (renderer.isEmpty())
        return false;
    SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
    HANDLE in[2] = {}, out[2] = {};
    if (!CreatePipe(&in[0], &in[1], &inherit, 0) || !CreatePipe(&out[0], &out[1], &inherit, 0))
        return false;
    SetHandleInformation(in[1], HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(out[0], HANDLE_FLAG_INHERIT, 0);
    const QString logPath = QDir::tempPath() + (m_store ? QStringLiteral("/flux-vision-motion-store.log")
                                                        : QStringLiteral("/flux-vision-motion.log"));
    HANDLE log = CreateFileW(wide(logPath), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit,
                             CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    /* Nothing but these three goes to the process. */
    HANDLE handles[3] = {in[0], out[1], log};
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    std::vector<std::uint8_t> buffer(size);
    auto *attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(buffer.data());
    InitializeProcThreadAttributeList(attributes, 1, 0, &size);
    UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles,
                              (log != INVALID_HANDLE_VALUE ? 3 : 2) * sizeof(HANDLE), nullptr, nullptr);
    STARTUPINFOEXW info{};
    info.StartupInfo.cb = sizeof info;
    info.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    info.StartupInfo.hStdInput = in[0];
    info.StartupInfo.hStdOutput = out[1];
    info.StartupInfo.hStdError = log != INVALID_HANDLE_VALUE ? log : nullptr;
    info.lpAttributeList = attributes;
    QString command = QStringLiteral("\"%1\" %2").arg(renderer, m_store ? QStringLiteral("--vision-store-server")
                                                                        : QStringLiteral("--vision-frame-server"));
    if (!m_adapter.isEmpty())
        command += QStringLiteral(" --adapter-luid ") + m_adapter;
    /* A store of its own (tests). */
    if (const QString config = qEnvironmentVariable("FLUX_VISION_MOTION_CONFIG"); m_store && !config.isEmpty())
        command += QStringLiteral(" --config-root \"%1\"").arg(config);
    std::wstring line = command.toStdWString();
    /* It draws text with the desktop's own fonts: not on the platform this
     * program may run on by itself (rendering without a window). */
    std::wstring environment;
    if (wchar_t *all = GetEnvironmentStringsW()) {
        for (const wchar_t *one = all; *one; one += std::wcslen(one) + 1)
            if (_wcsnicmp(one, L"QT_QPA_", 7) != 0)
                environment.append(one, std::wcslen(one) + 1);
        FreeEnvironmentStringsW(all);
    }
    environment.push_back(L'\0');
    PROCESS_INFORMATION process{};
    const BOOL made = CreateProcessW(wide(renderer), line.data(), nullptr, nullptr, TRUE,
                                     CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT |
                                         CREATE_UNICODE_ENVIRONMENT,
                                     environment.data(),
                                     wide(QDir::toNativeSeparators(QFileInfo(renderer).absolutePath())),
                                     &info.StartupInfo, &process);
    DeleteProcThreadAttributeList(attributes);
    CloseHandle(in[0]);
    CloseHandle(out[1]);
    if (log != INVALID_HANDLE_VALUE)
        CloseHandle(log);
    if (!made) {
        CloseHandle(in[1]);
        CloseHandle(out[0]);
        return false;
    }
    /* It ends with this process, whichever way that ends. */
    m_job = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit{};
    limit.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(m_job, JobObjectExtendedLimitInformation, &limit, sizeof limit);
    AssignProcessToJobObject(m_job, process.hProcess);
    ResumeThread(process.hThread);
    CloseHandle(process.hThread);
    m_process = process.hProcess;
    {
        std::lock_guard write(m_writeMutex);
        m_stdin = in[1];
    }
    {
        std::lock_guard lock(m_mutex);
        m_running = true;
        m_ready = false;
    }
    m_reader = std::thread([this, pipe = out[0]] { read(pipe); });
    std::unique_lock lock(m_mutex);
    m_changed.wait_for(lock, std::chrono::seconds(60), [&] { return m_ready || !m_running; });
    if (m_ready)
        return true;
    ++m_failures;
    return false;
}

void MotionServer::read(void *pipe)
{
    QByteArray line;
    std::vector<char> buffer(1 << 16);
    DWORD got = 0;
    while (ReadFile(pipe, buffer.data(), DWORD(buffer.size()), &got, nullptr) && got) {
        line.append(buffer.data(), got);
        for (qsizetype end; (end = line.indexOf('\n')) >= 0; line.remove(0, end + 1)) {
            const QJsonObject message = QJsonDocument::fromJson(line.left(end)).object();
            if (message.value("event") == QLatin1String("ready")) {
                std::lock_guard lock(m_mutex);
                m_ready = message.value("protocol").toInt() == kProtocol;
                m_changed.notify_all();
                continue;
            }
            Done done;
            {
                std::lock_guard lock(m_mutex);
                const auto found = m_waiting.find(message.value("id").toInteger());
                if (found == m_waiting.end())
                    continue;
                done = std::move(found->second);
                m_waiting.erase(found);
            }
            done(message);
        }
    }
    CloseHandle(pipe);
    DWORD code = 0;
    WaitForSingleObject(m_process, 2000);
    GetExitCodeProcess(m_process, &code);
    if (code)
        qWarning("Flux Motion's renderer ended with 0x%lx", code);
    std::map<qint64, Done> left;
    {
        std::lock_guard lock(m_mutex);
        if (m_ready && !m_waiting.empty())
            ++m_failures; /* it stopped while drawing */
        m_running = m_ready = false;
        left.swap(m_waiting);
        m_changed.notify_all();
    }
    for (auto &[id, done] : left)
        done(failure(QStringLiteral("Flux Motion's renderer stopped.")));
}

void MotionServer::post(QJsonObject request, Done done)
{
    if (!start()) {
        done(failure(rendererPath().isEmpty()
                         ? QCoreApplication::translate("MotionServer", "Flux Motion is not installed.")
                         : QCoreApplication::translate("MotionServer", "Flux Motion's renderer did not start. It may "
                                                                       "need an update.")));
        return;
    }
    qint64 id = 0;
    {
        std::lock_guard lock(m_mutex);
        id = ++m_next;
        m_waiting.emplace(id, std::move(done));
    }
    request.insert("id", id);
    const QByteArray line = QJsonDocument(request).toJson(QJsonDocument::Compact) + '\n';
    bool sent = false;
    {
        std::lock_guard write(m_writeMutex);
        DWORD wrote = 0;
        sent = m_stdin && WriteFile(m_stdin, line.constData(), DWORD(line.size()), &wrote, nullptr) &&
               wrote == DWORD(line.size());
    }
    if (sent)
        return;
    Done mine;
    {
        std::lock_guard lock(m_mutex);
        if (const auto found = m_waiting.find(id); found != m_waiting.end()) {
            mine = std::move(found->second);
            m_waiting.erase(found);
        }
    }
    if (mine)
        mine(failure(QStringLiteral("Flux Motion's renderer stopped.")));
}

QJsonObject MotionServer::ask(QJsonObject request)
{
    auto promise = std::make_shared<std::promise<QJsonObject>>();
    auto answer = promise->get_future();
    post(std::move(request), [promise](const QJsonObject &message) { promise->set_value(message); });
    return answer.get();
}

/* m_mutex is not held; the slot is marked busy. */
void MotionServer::submit(const std::shared_ptr<Slot> &slot, QJsonObject request, bool tell)
{
    const QJsonObject asked = request;
    request.insert("command", "frame");
    request.insert("shm", slot->memory->name);
    request.insert("capacity", double(slot->memory->size));
    post(request, [this, slot, asked, tell](const QJsonObject &answer) {
        const std::uint32_t width = std::uint32_t(answer.value("width").toInt());
        const std::uint32_t height = std::uint32_t(answer.value("height").toInt());
        const std::size_t size = std::size_t(width) * height * 4;
        const bool ok = answer.value("ok").toBool() && size && size <= slot->memory->size;
        if (!ok && size > slot->memory->size && answer.value("error") == QLatin1String("size")) {
            /* Larger than there was room for. */
            slot->memory = std::make_shared<Memory>(size);
            if (slot->memory->data) {
                /* Not from the reader's own thread: writing may have to wait
                 * for the other side to read. */
                std::thread([this, slot, asked, tell] { submit(slot, asked, tell); }).detach();
                return;
            }
        }
        FramePtr made;
        if (ok) {
            auto frame = std::make_shared<VideoFrame>();
            frame->width = width;
            frame->height = height;
            frame->format = DXGI_FORMAT_B8G8R8A8_UNORM;
            frame->premultiplied = true;
            frame->opaque = false;
            frame->serial = next_frame_serial();
            frame->data.assign(slot->memory->data, slot->memory->data + size);
            made = std::move(frame);
        }
        std::shared_ptr<std::promise<void>> busy;
        std::function<void()> arrived;
        {
            std::lock_guard lock(m_mutex);
            if (made)
                slot->latest = std::move(made);
            slot->failed = !ok;
            if (ok)
                m_failures = 0;
            slot->asked = asked;
            busy = std::move(slot->busy);
            if (tell)
                arrived = m_arrived;
            if (!ok)
                qWarning("Flux Motion: %s", qPrintable(answer.value("error").toString()));
        }
        if (busy)
            busy->set_value();
        if (arrived)
            arrived();
    });
}

FramePtr MotionServer::picture(const TitleRequest &r)
{
    std::shared_ptr<Slot> slot;
    {
        std::lock_guard lock(m_mutex);
        auto &held = m_slots[r.key];
        if (!held)
            held = std::make_shared<Slot>();
        slot = held;
        slot->used = ++m_clock;
        while (m_slots.size() > kSlots) {
            auto oldest = m_slots.begin();
            for (auto it = m_slots.begin(); it != m_slots.end(); ++it)
                if (it->second->used < oldest->second->used)
                    oldest = it;
            m_slots.erase(oldest);
        }
    }
    QJsonObject settings;
    for (auto it = r.settings.begin(); it != r.settings.end(); ++it)
        settings.insert(it.key(), it.value());
    for (int round = 0; round < 4; ++round) {
        std::shared_future<void> pending;
        {
            std::lock_guard lock(m_mutex);
            if (slot->busy && !r.wait)
                return slot->latest;
        }
        /* One request of a clip at a time: they share the memory. */
        QJsonObject request{{"key", r.key},   {"path", r.path},         {"settings", settings}, {"time", r.time},
                            {"until", r.until}, {"fps", r.fps},         {"portrait", r.portrait},
                            {"stamp", stamp_of(r.path)}};
        std::future<void> done;
        {
            std::unique_lock lock(m_mutex);
            if (slot->busy) {
                m_changed.wait_for(lock, std::chrono::milliseconds(5), [&] { return !slot->busy; });
                --round;
                continue;
            }
            QJsonArray inputs;
            for (auto it = r.inputs.begin(); it != r.inputs.end(); ++it) {
                const FramePtr &frame = it.value();
                if (!frame)
                    continue;
                auto &[serial, memory] = slot->inputs[it.key()];
                if (!memory || memory->size < frame->data.size())
                    memory = std::make_shared<Memory>(frame->data.size());
                if (!memory->data)
                    continue;
                if (serial != frame->serial)
                    std::memcpy(memory->data, frame->data.data(), frame->data.size());
                serial = frame->serial;
                inputs.append(QJsonObject{{"place", it.key()},
                                          {"shm", memory->name},
                                          {"width", int(frame->width)},
                                          {"height", int(frame->height)},
                                          {"serial", double(frame->serial)}});
            }
            request.insert("inputs", inputs);
            if (slot->asked == request)
                return slot->failed ? nullptr : slot->latest;
            if (!slot->memory)
                slot->memory = std::make_shared<Memory>(std::size_t(1920) * 1080 * 4);
            if (!slot->memory->data)
                return nullptr;
            slot->busy = std::make_shared<std::promise<void>>();
            done = slot->busy->get_future();
        }
        if (r.wait) {
            /* Whoever asked is here: nobody else has to draw again. */
            submit(slot, request, false);
            done.wait();
            continue; /* the next round finds it, or that it failed */
        }
        bool ready = false;
        {
            std::lock_guard lock(m_mutex);
            ready = m_ready;
        }
        if (ready) {
            submit(slot, request);
            /* It takes a few milliseconds: this frame can still have it. With
             * many frames a second the next one has it, and none is lost. */
            bool first = false;
            {
                std::lock_guard lock(m_mutex);
                first = !slot->latest;
            }
            done.wait_for(std::chrono::milliseconds(first ? 15 : std::clamp(int(350 / std::max(1.0, r.fps)), 4, 15)));
        } else {
            /* Starting takes a while, not to be spent here. */
            std::thread([this, slot, request] { submit(slot, request); }).detach();
        }
        std::lock_guard lock(m_mutex);
        return slot->latest;
    }
    return nullptr;
}

bool MotionServer::describe(MediaItem &item, QString *error)
{
    const QJsonObject info = ask({{"command", "describe"}, {"path", item.path}});
    if (!info.value("ok").toBool()) {
        if (error)
            *error = info.value("error").toString();
        return false;
    }
    item.kind = MediaKind::Title;
    item.width = info.value("width").toInt();
    item.height = info.value("height").toInt();
    item.video = true;
    item.audio = info.value("hasAudio").toBool();
    if (item.name.isEmpty())
        item.name = info.value("name").toString();
    const double length = info.value("duration").toDouble();
    const int mode = info.value("mode").toInt();
    /* One that loops or holds is as long as its clip. */
    item.duration = mode == 0 ? length : 0;
    const auto text = [](const QJsonValue &list) {
        return QString::fromUtf8(QJsonDocument(list.toArray()).toJson(QJsonDocument::Compact));
    };
    item.settings[QStringLiteral("title")] = info.value("title").toString();
    item.settings[QStringLiteral("length")] = QString::number(length);
    item.settings[QStringLiteral("mode")] = QString::number(mode);
    item.settings[QStringLiteral("portrait")] = info.value("portrait").toBool() ? QStringLiteral("1") : QString();
    item.settings[QStringLiteral("fields")] = text(info.value("fields"));
    item.settings[QStringLiteral("cameras")] = text(info.value("cameras"));
    item.settings[QStringLiteral("places")] = text(info.value("places"));
    return true;
}

bool MotionServer::sound(const QString &path, double until, const QString &out)
{
    const QJsonObject answer = ask({{"command", "audio"}, {"path", path}, {"until", until}, {"out", out}});
    return answer.value("ok").toBool() && answer.value("sound").toBool();
}

/* ---- sounds ---- */

struct TitleSounds::State {
    std::shared_ptr<MotionServer> server;
    QString folder;
    std::mutex mutex;
    std::condition_variable changed;
    std::map<QString, bool> made; /* by file: whether there is one */
    std::set<QString> making;
};

TitleSounds::TitleSounds(std::shared_ptr<MotionServer> server, QString folder) : m_state(std::make_shared<State>())
{
    m_state->server = std::move(server);
    m_state->folder = std::move(folder);
    QDir().mkpath(m_state->folder);
}

TitleSounds::~TitleSounds() = default;

QString TitleSounds::path(const MediaItem &item, double until, bool exact)
{
    if (!item.audio || !m_state->server)
        return {};
    /* A graphic that plays once sounds the same however long its clip is. */
    if (item.settings.value(QStringLiteral("mode")).toInt() == 0)
        until = 0;
    const QByteArray key = QCryptographicHash::hash(
        QStringLiteral("%1|%2|%3").arg(item.path.toLower(), stamp_of(item.path)).arg(until, 0, 'f', 3).toUtf8(),
        QCryptographicHash::Sha1);
    const QString out = m_state->folder + QStringLiteral("/title-") + QString::fromLatin1(key.toHex()) + QStringLiteral(".wav");
    std::unique_lock lock(m_state->mutex);
    if (const auto found = m_state->made.find(out); found != m_state->made.end())
        return found->second ? out : QString();
    if (QFileInfo::exists(out)) {
        m_state->made[out] = true;
        return out;
    }
    if (m_state->making.insert(out).second)
        std::thread([state = m_state, path = item.path, until, out] {
            const QString part = out + QStringLiteral(".part");
            const bool ok = state->server->sound(path, until, part) && QFile::rename(part, out);
            std::lock_guard done(state->mutex);
            state->made[out] = ok;
            state->making.erase(out);
            state->changed.notify_all();
        }).detach();
    if (!exact)
        return {};
    m_state->changed.wait(lock, [&] { return m_state->made.count(out) > 0; });
    return m_state->made[out] ? out : QString();
}

} // namespace flux::vision
