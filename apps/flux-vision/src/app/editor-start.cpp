/* The start screen's list: the projects that were open last, each with a
 * picture of it. The pictures are made from the files themselves, one after
 * the other, while the screen is there; a project saved since gets a new one. */

#include "editor.h"

#include "app-settings.h"
#include "workspace.h"

#include "core/plugins.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QLocale>
#include <QPointer>
#include <QProcess>
#include <QThreadPool>
#include <QUrl>

#include <algorithm>
#include <cmath>
#include <memory>
#include <utility>

namespace flux::vision {

namespace {

constexpr int kPictureHeight = 360;

QString pictures_folder() { return Workspace::dataRootPath() + QStringLiteral("/project-pictures"); }

/* One file has one picture at a time: "<its path>-<when it was saved>.jpg". */
QString picture_start(const QString &path)
{
    return QString::fromLatin1(QCryptographicHash::hash(path.toLower().toUtf8(), QCryptographicHash::Sha1).toHex()) + QLatin1Char('-');
}

QString picture_name(const QString &path)
{
    return picture_start(path) + QString::number(QFileInfo(path).lastModified().toMSecsSinceEpoch()) + QStringLiteral(".jpg");
}

} // namespace

QVariantList Editor::recentProjects() const
{
    const QDir pictures(pictures_folder());
    const QStringList drawn = pictures.entryList({QStringLiteral("*.jpg")}, QDir::Files, QDir::Time);
    QVariantList list;
    for (const QString &path : recent()) {
        const QFileInfo file(path);
        /* One of how it was, until the new one is here. */
        const QString start = picture_start(path);
        const auto picture = std::find_if(drawn.begin(), drawn.end(), [&](const QString &name) { return name.startsWith(start); });
        list << QVariantMap{{QStringLiteral("path"), path},
                            {QStringLiteral("name"), file.completeBaseName()},
                            {QStringLiteral("folder"), QDir::toNativeSeparators(file.absolutePath())},
                            {QStringLiteral("saved"), QLocale().toString(file.lastModified(), QLocale::ShortFormat)},
                            {QStringLiteral("picture"),
                             picture == drawn.end() ? QString() : QUrl::fromLocalFile(pictures.filePath(*picture)).toString()}};
    }
    return list;
}

void Editor::removeRecent(const QString &path)
{
    QStringList list = AppSettings::instance()->value(QStringLiteral("recentProjects")).toStringList();
    list.removeAll(path);
    AppSettings::instance()->setValue(QStringLiteral("recentProjects"), QVariant(list));
    emit recentChanged();
}

void Editor::revealFile(const QString &path) const
{
    QProcess::startDetached(QStringLiteral("explorer.exe"), {QStringLiteral("/select,") + QDir::toNativeSeparators(path)});
}

void Editor::drawRecent()
{
    if (m_recentDrawing)
        return;
    const QDir pictures(pictures_folder());
    QString path;
    for (const QString &one : recent())
        if (const QString name = picture_name(one); !m_recentTried.contains(name) && !pictures.exists(name)) {
            m_recentTried.insert(name);
            path = one;
            break;
        }
    if (path.isEmpty()) {
        /* Those of projects that left the list go. */
        QStringList starts;
        for (const QString &one : AppSettings::instance()->value(QStringLiteral("recentProjects")).toStringList())
            starts << picture_start(one);
        for (const QString &old : pictures.entryList({QStringLiteral("*.jpg")}, QDir::Files))
            if (std::none_of(starts.begin(), starts.end(), [&](const QString &start) { return old.startsWith(start); }))
                QFile::remove(pictures.filePath(old));
        return;
    }
    m_recentDrawing = true;
    const int turn = m_recentTurn;
    const QPointer<Editor> self(this);
    /* Read elsewhere: a long project takes a while. */
    QThreadPool::globalInstance()->start([self, path, turn] {
        const QString name = picture_name(path);
        auto project = std::make_shared<Project>();
        QString error;
        const bool ok = load_project(path, *project, &error);
        QMetaObject::invokeMethod(qApp, [self, path, name, project, ok, turn] {
            if (!self || self->m_recentTurn != turn)
                return;
            const Sequence *s = project->active();
            if (!s && !project->sequences.isEmpty())
                s = &project->sequences.first();
            if (!ok || !s || s->length() <= 0) {
                self->m_recentDrawing = false;
                self->drawRecent();
                return;
            }
            Shot shot;
            shot.id = s->id;
            shot.frame = s->length() / 3; /* the start is often black */
            shot.height = kPictureHeight;
            shot.width = std::clamp(int(std::lround(double(kPictureHeight) * s->width / s->height)) / 2 * 2, 16, kPictureHeight * 4);
            shot.project = *project;
            plugins::resolve(shot.project);
            self->m_player->still(shot, [self, path, name, turn](QImage image) {
                const QDir folder(pictures_folder());
                folder.mkpath(QStringLiteral("."));
                if (!image.isNull() && image.convertToFormat(QImage::Format_RGB888).save(folder.filePath(name), "JPG", 88))
                    for (const QString &old : folder.entryList({picture_start(path) + QStringLiteral("*.jpg")}, QDir::Files))
                        if (old != name)
                            QFile::remove(folder.filePath(old));
                QMetaObject::invokeMethod(qApp, [self, turn] {
                    if (!self)
                        return;
                    emit self->recentChanged();
                    if (self->m_recentTurn == turn) {
                        self->m_recentDrawing = false;
                        self->drawRecent();
                    }
                }, Qt::QueuedConnection);
            });
        }, Qt::QueuedConnection);
    });
}

/* Another project is open: its own pictures come first. */
void Editor::stopRecent()
{
    ++m_recentTurn;
    if (std::exchange(m_recentDrawing, false))
        m_recentTried.clear();
}

} // namespace flux::vision
