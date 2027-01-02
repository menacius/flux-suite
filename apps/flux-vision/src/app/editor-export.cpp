/* Finished films: Flux Encoder makes them. And the plugins' folder. */

#include "editor.h"

#include "workspace.h"

#include "flux-encoder-client.h"

#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QKeySequence>
#include <QQuickGraphicsDevice>
#include <QQuickWindow>
#include <QRegularExpression>

namespace flux::vision {

/* The sequence as it is now, in a file of its own: what is changed later does
 * not change a film that waits in Flux Encoder's queue. */
void Editor::exportSequence()
{
    keepPlugins();
    const Sequence *s = active();
    if (!s || s->length() <= 0) {
        complain(tr("There is nothing in the sequence to export."));
        return;
    }
    const QDir folder(Workspace::dataRootPath() + QStringLiteral("/exports"));
    folder.mkpath(QStringLiteral("."));
    const QDateTime old = QDateTime::currentDateTime().addDays(-90);
    for (const QFileInfo &file : folder.entryInfoList({QStringLiteral("*.") + QLatin1String(kProjectSuffix)}, QDir::Files))
        if (file.lastModified() < old)
            QFile::remove(file.absoluteFilePath());
    QString name = s->name;
    static const QRegularExpression bad(QStringLiteral("[\\\\/:*?\"<>|]"));
    name.replace(bad, QStringLiteral("_"));
    const QString path = folder.absoluteFilePath(QStringLiteral("%1 %2.%3").arg(name,
        QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss")), QLatin1String(kProjectSuffix)));
    QString error;
    if (!save_project(path, m_project, &error)) {
        complain(tr("The project could not be saved: %1").arg(error));
        return;
    }
    const auto ms = [s](qint64 frame) { return qint64(std::llround(s->rate.seconds(frame) * 1000)); };
    fxm::encoder::ExportRequest request;
    request.application = QStringLiteral("flux-vision");
    request.project_id = s->id;
    request.project_name = s->name;
    request.project_store_path = path;
    request.source = {{QStringLiteral("width"), s->width},
                      {QStringLiteral("height"), s->height},
                      {QStringLiteral("frame_rate"), s->rate.fps()},
                      {QStringLiteral("duration_ms"), ms(s->length())}};
    /* Between the in and out points, when both are there. */
    if (s->in >= 0 && s->out > s->in) {
        request.source.insert(QStringLiteral("range_start_ms"), ms(s->in));
        request.source.insert(QStringLiteral("range_end_ms"), ms(std::min(s->out, s->length())));
    }
    /* It is the one that may come to the front now. */
    AllowSetForegroundWindow(ASFW_ANY);
    work(tr("Opening Flux Encoder…"), [this, request](Task &) -> Finish {
        QString why;
        const bool ok = fxm::encoder::FluxEncoderClient::instance().openExport(request, &why);
        return [this, ok, why] {
            if (ok)
                emit message(tr("The film's settings are open in Flux Encoder."), false);
            else if (why.contains(QLatin1String("is not a Flux Motion project")))
                complain(tr("This Flux Encoder does not know Flux Vision yet. Update it in the Flux Suite installer."));
            else
                complain(tr("The film could not be given to Flux Encoder: %1").arg(why));
        };
    });
}

void Editor::openPluginsFolder() const
{
    const QString folder = Workspace::dataRootPath() + QStringLiteral("/plugins");
    QDir().mkpath(folder);
    QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
}

void Editor::shareDevice(QWindow *window)
{
    auto &context = m_player->context();
    if (auto *quick = qobject_cast<QQuickWindow *>(window))
        quick->setGraphicsDevice(QQuickGraphicsDevice::fromDeviceAndContext(context.device(), context.interfaceQueue()));
}

QString Editor::keyName(int key, int modifiers) const
{
    if (key == 0 || key == Qt::Key_unknown || (key >= Qt::Key_Shift && key <= Qt::Key_ScrollLock) || key == Qt::Key_AltGr ||
        key == Qt::Key_Super_L || key == Qt::Key_Super_R)
        return {};
    if (key == Qt::Key_Backtab)
        key = Qt::Key_Tab;
    const Qt::KeyboardModifiers held = Qt::KeyboardModifiers(modifiers) & ~Qt::KeypadModifier;
    return QKeySequence(QKeyCombination(held, Qt::Key(key))).toString(QKeySequence::PortableText);
}

} // namespace flux::vision
