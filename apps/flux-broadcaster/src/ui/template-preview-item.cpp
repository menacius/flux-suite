#include "template-preview-item.h"

#include "engine-controller.h"
#include "title-store.h"
#include "../engine/motion/motion-link.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QFileInfo>
#include <QDateTime>
#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLinearGradient>
#include <QPainter>
#include <QProcessEnvironment>
#include <QTemporaryDir>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <list>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <windows.h>

/* The frames made so far, as JPEGs over the backdrop of the lists. */
struct TemplatePreviewItem::Clip {
    std::mutex mutex;
    std::vector<QByteArray> frames;
    double fps = 30.0;
    bool done = false;
    bool failed = false;
};

struct TemplatePreviewItem::Job {
    std::shared_ptr<Clip> clip;
    QStringList subject;
    std::atomic<bool> cancelled{false};
    std::atomic<bool> finished{false};
    std::thread thread;
    ~Job()
    {
        cancelled = true;
        if (thread.joinable())
            thread.join();
    }
};

namespace {

using Clip = TemplatePreviewItem::Clip;
using Job = TemplatePreviewItem::Job;

constexpr int kLongSide = 480;
constexpr int kLongestMs = 12000;
constexpr int kAhead = 20; /* frames made before they are due */
constexpr std::size_t kKept = 12;

/* Interface thread: clips that are whole, the last used first, and the jobs
 * whose thread may still run. */
std::list<std::pair<QString, std::shared_ptr<Clip>>> g_kept;
std::vector<std::shared_ptr<Job>> g_jobs;
/* One renderer at a time. */
std::mutex g_renderer;

void clear_jobs(bool all)
{
    if (all)
        for (const auto &job : g_jobs)
            job->cancelled = true;
    std::erase_if(g_jobs, [all](const std::shared_ptr<Job> &job) { return all || job->finished; });
}

/* A renderer and the pipe it writes to. The pipe is small and read only as
 * the frames are wanted, so the renderer waits (QProcess would take all of
 * them into memory). It ends with this, or with the app. */
class Renderer {
public:
    ~Renderer()
    {
        if (m_process) {
            if (WaitForSingleObject(m_process, 0) != WAIT_OBJECT_0) {
                TerminateProcess(m_process, 1);
                WaitForSingleObject(m_process, 2000);
            }
            CloseHandle(m_process);
        }
        if (m_output)
            CloseHandle(m_output);
        if (m_job)
            CloseHandle(m_job);
    }

    bool start(const QString &program, const QStringList &arguments, const QString &temporary)
    {
        SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
        HANDLE write = nullptr;
        if (!CreatePipe(&m_output, &write, &inherit, 1 << 20))
            return false;
        SetHandleInformation(m_output, HANDLE_FLAG_INHERIT, 0);
        HANDLE none = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit,
                                  OPEN_EXISTING, 0, nullptr);

        /* Only these are inherited. */
        HANDLE inherited[2] = {write, none};
        SIZE_T attributeSize = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &attributeSize);
        std::vector<std::uint8_t> attributeBuffer(attributeSize);
        auto *attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributeBuffer.data());
        InitializeProcThreadAttributeList(attributes, 1, 0, &attributeSize);
        UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited, sizeof(inherited),
                                  nullptr, nullptr);
        STARTUPINFOEXW startup{};
        startup.StartupInfo.cb = sizeof(startup);
        startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        startup.StartupInfo.hStdInput = none;
        startup.StartupInfo.hStdOutput = write;
        startup.StartupInfo.hStdError = none;
        startup.lpAttributeList = attributes;

        const auto quoted = [](QString text) {
            /* A backslash before the closing quote would escape it. */
            if (text.endsWith(QLatin1Char('\\')))
                text += QLatin1Char('\\');
            return QLatin1Char('"') + text + QLatin1Char('"');
        };
        QString command = quoted(QDir::toNativeSeparators(program));
        for (const QString &argument : arguments)
            command += QLatin1Char(' ') + quoted(argument);
        /* What an ended renderer leaves behind goes with our folder. */
        QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
        environment.insert(QStringLiteral("TEMP"), QDir::toNativeSeparators(temporary));
        environment.insert(QStringLiteral("TMP"), QDir::toNativeSeparators(temporary));
        std::wstring block;
        for (const QString &entry : environment.toStringList())
            block += entry.toStdWString() + L'\0';
        block += L'\0';

        std::wstring line = command.toStdWString();
        const std::wstring folder = QDir::toNativeSeparators(QFileInfo(program).absolutePath()).toStdWString();
        PROCESS_INFORMATION process{};
        const BOOL created = CreateProcessW(nullptr, line.data(), nullptr, nullptr, TRUE,
                                            CREATE_NO_WINDOW | CREATE_SUSPENDED | BELOW_NORMAL_PRIORITY_CLASS |
                                                CREATE_UNICODE_ENVIRONMENT | EXTENDED_STARTUPINFO_PRESENT,
                                            block.data(), folder.c_str(), &startup.StartupInfo, &process);
        DeleteProcThreadAttributeList(attributes);
        CloseHandle(write);
        if (none != INVALID_HANDLE_VALUE)
            CloseHandle(none);
        if (!created)
            return false;
        m_process = process.hProcess;
        m_job = CreateJobObjectW(nullptr, nullptr);
        if (m_job) {
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
            limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            SetInformationJobObject(m_job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
            AssignProcessToJobObject(m_job, m_process);
        }
        ResumeThread(process.hThread);
        CloseHandle(process.hThread);
        return true;
    }

    /* Up to `size` bytes; fewer at the end of the output, or when cancelled. */
    std::size_t read(char *to, std::size_t size, const std::atomic<bool> &cancelled)
    {
        std::size_t done = 0;
        while (done < size && !cancelled) {
            DWORD waiting = 0, got = 0;
            if (!PeekNamedPipe(m_output, nullptr, 0, nullptr, &waiting, nullptr))
                break; /* it closed its end */
            if (!waiting) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                continue;
            }
            if (!ReadFile(m_output, to + done, DWORD(std::min<std::size_t>(size - done, waiting)), &got, nullptr))
                break;
            done += got;
        }
        return done;
    }

private:
    HANDLE m_process = nullptr, m_output = nullptr, m_job = nullptr;
};

QByteArray packed(const QImage &frame, const QSize &size)
{
    QImage picture(size, QImage::Format_RGB32);
    QPainter painter(&picture);
    /* The lists' backdrop (TemplateLibraryWindow.qml). */
    QLinearGradient backdrop(0, 0, 0, size.height());
    backdrop.setColorAt(0, QColor(0x3a, 0x41, 0x50));
    backdrop.setColorAt(1, QColor(0x1c, 0x20, 0x28));
    painter.fillRect(picture.rect(), backdrop);
    painter.drawImage(0, 0, frame.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
    painter.end();
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    picture.save(&buffer, "JPG", 88);
    return bytes;
}

/* The job's thread. Returns whether every frame was made. */
bool make(Job &job)
{
    std::lock_guard one(g_renderer);
    const QString renderer = QString::fromStdWString(flux::broadcaster::engine::MotionLink::rendererPath());
    const QTemporaryDir temporary;
    if (job.cancelled || renderer.isEmpty() || !temporary.isValid())
        return false;

    /* Its size and length first. */
    const bool file = job.subject.value(0) == QLatin1String("--project-file");
    int width = 0, height = 0, duration = 0;
    {
        Renderer inspect;
        QStringList arguments{QStringLiteral("--inspect-project-file"), file ? job.subject.value(1) : QString()};
        if (!file)
            arguments += job.subject;
        QByteArray text(64 * 1024, '\0');
        if (!inspect.start(renderer, arguments, temporary.path()))
            return false;
        text.truncate(qsizetype(inspect.read(text.data(), std::size_t(text.size()), job.cancelled)));
        const QJsonObject info = QJsonDocument::fromJson(text).object();
        width = info.value(QStringLiteral("width")).toInt();
        height = info.value(QStringLiteral("height")).toInt();
        duration = std::min(kLongestMs, info.value(QStringLiteral("durationMs")).toInt());
    }
    if (job.cancelled || width <= 0 || height <= 0 || width > 8192 || height > 8192 || duration <= 0)
        return false;

    const double fps = job.clip->fps;
    Renderer process;
    if (!process.start(renderer,
                       job.subject + QStringList{QStringLiteral("--flux-encoder-render-raw"),
                                                 QStringLiteral("--render-frame-rate"), QString::number(fps),
                                                 QStringLiteral("--render-duration-ms"), QString::number(duration)},
                       temporary.path()))
        return false;
    const QSize size = QSize(width, height).scaled(kLongSide, kLongSide, Qt::KeepAspectRatio).expandedTo({2, 2});
    std::vector<char> bytes(std::size_t(width) * height * 4);
    QElapsedTimer clock;
    const int wanted = std::max(1, int(std::ceil(duration / 1000.0 * fps - 1e-7)));
    int made = 0;
    while (made < wanted && process.read(bytes.data(), bytes.size(), job.cancelled) == bytes.size()) {
        if (!clock.isValid())
            clock.start();
        const QByteArray frame = packed(QImage(reinterpret_cast<const uchar *>(bytes.data()), width, height, width * 4,
                                               QImage::Format_ARGB32_Premultiplied),
                                        size);
        {
            std::lock_guard lock(job.clip->mutex);
            job.clip->frames.push_back(frame);
        }
        ++made;
        /* The renderer waits with us: no more of the GPU than it plays. */
        while (!job.cancelled && made > clock.elapsed() / 1000.0 * fps + kAhead)
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return made == wanted;
}

} // namespace

TemplatePreviewItem::TemplatePreviewItem(QQuickItem *parent) : PictureItem(parent)
{
    m_delay.setSingleShot(true);
    m_delay.setInterval(200);
    connect(&m_delay, &QTimer::timeout, this, &TemplatePreviewItem::begin);
    m_tick.setTimerType(Qt::PreciseTimer);
    connect(&m_tick, &QTimer::timeout, this, &TemplatePreviewItem::tick);
}

TemplatePreviewItem::~TemplatePreviewItem()
{
    stop();
}

void TemplatePreviewItem::setFile(const QString &file)
{
    if (file == m_file)
        return;
    m_file = file;
    emit subjectChanged();
    restart();
}

void TemplatePreviewItem::setTitle(const QString &title)
{
    if (title == m_title)
        return;
    m_title = title;
    emit subjectChanged();
    restart();
}

void TemplatePreviewItem::setRevision(const QString &revision)
{
    if (revision == m_revision)
        return;
    m_revision = revision;
    emit subjectChanged();
}

void TemplatePreviewItem::setPlaying(bool playing)
{
    if (playing == m_playing)
        return;
    m_playing = playing;
    emit playingChanged();
    restart();
}

void TemplatePreviewItem::setLoading(bool loading)
{
    if (loading == m_loading)
        return;
    m_loading = loading;
    emit loadingChanged();
}

void TemplatePreviewItem::restart()
{
    stop();
    if (m_playing && !(m_file.isEmpty() && m_title.isEmpty()))
        m_delay.start();
}

void TemplatePreviewItem::stop()
{
    m_delay.stop();
    m_tick.stop();
    if (m_job)
        m_job->cancelled = true;
    m_job.reset();
    m_clip.reset();
    setLoading(false);
    setPicture({});
    clear_jobs(false);
}

void TemplatePreviewItem::begin()
{
    QStringList subject;
    QString key;
    if (!m_file.isEmpty()) {
        const QFileInfo info(m_file);
        subject = {QStringLiteral("--project-file"), QDir::toNativeSeparators(info.absoluteFilePath())};
        key = m_file + QLatin1Char('|') + QString::number(info.lastModified().toMSecsSinceEpoch());
    } else {
        const EngineController *controller = EngineController::instance();
        subject = {QStringLiteral("--title-id"), m_title, QStringLiteral("--config-root"), titlestore::root(),
                   QStringLiteral("--project-scope"), controller ? controller->titleScope() : QString()};
        key = subject.join(QLatin1Char('|')) + QLatin1Char('|') +
              QString::number(qHash(m_revision));
    }
    const auto kept = std::find_if(g_kept.begin(), g_kept.end(), [&](const auto &entry) { return entry.first == key; });
    if (kept != g_kept.end()) {
        g_kept.splice(g_kept.begin(), g_kept, kept);
        m_clip = g_kept.front().second;
    } else {
        m_clip = std::make_shared<Clip>();
        m_job = std::make_shared<Job>();
        m_job->clip = m_clip;
        m_job->subject = subject;
        static bool ends = false;
        if (!std::exchange(ends, true))
            connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, [] { clear_jobs(true); });
        g_jobs.push_back(m_job);
        /* The job outlives this: g_jobs lets go of it once it is finished. */
        m_job->thread = std::thread([job = m_job.get()] {
            const bool whole = make(*job);
            {
                std::lock_guard lock(job->clip->mutex);
                job->clip->done = whole;
                job->clip->failed = !whole;
            }
            job->finished = true;
        });
        /* Kept once it is whole (tick). */
        m_key = key;
        setLoading(true);
    }
    m_shown = -1;
    m_held = 0;
    m_clock.start();
    m_tick.start(std::max(1, int(1000.0 / m_clip->fps / 2)));
}

void TemplatePreviewItem::tick()
{
    if (!m_clip)
        return;
    QByteArray frame;
    int at = -1;
    {
        std::lock_guard lock(m_clip->mutex);
        const int count = int(m_clip->frames.size());
        if (m_clip->failed) {
            /* What there is no renderer or no template for: the still. */
            m_tick.stop();
            QMetaObject::invokeMethod(this, [this] { setLoading(false); }, Qt::QueuedConnection);
            return;
        }
        if (m_clip->done && m_job) {
            g_kept.emplace_front(m_key, m_clip);
            if (g_kept.size() > kKept)
                g_kept.pop_back();
            m_job.reset();
        }
        /* A few frames first, then on time; it waits where the renderer is
         * behind, and starts again half a second after its end. */
        if (m_shown < 0 && !m_clip->done && count < 6) {
            m_held = m_clock.elapsed();
            return;
        }
        at = int((m_clock.elapsed() - m_held) / 1000.0 * m_clip->fps);
        if (at >= count) {
            if (!m_clip->done) {
                m_held += qint64((at - count + 1) * 1000.0 / m_clip->fps);
                at = count - 1;
            } else if (at >= count + int(m_clip->fps / 2)) {
                m_held = m_clock.elapsed();
                at = 0;
            } else {
                at = count - 1;
            }
        }
        if (at < 0 || at == m_shown)
            return;
        frame = m_clip->frames[std::size_t(at)];
    }
    m_shown = at;
    setLoading(false);
    setPicture(QImage::fromData(frame, "JPG"));
}
