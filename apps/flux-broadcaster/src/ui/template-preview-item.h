#pragma once

/* A graphic in motion, for the lists they are chosen from: a template's file,
 * or a title of the collection, plays from its beginning while `playing`.
 *
 * The frames come from a Flux Motion renderer of its own (its offline mode),
 * at a low priority and no faster than they are shown, so the graphics that
 * are on air are not touched. They are kept, small, for the next time. */

#include "picture-item.h"

#include <QElapsedTimer>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

#include <memory>

class TemplatePreviewItem : public PictureItem {
    Q_OBJECT
    QML_ELEMENT
    /* One of the two: a template or project file, or a title's id. */
    Q_PROPERTY(QString file READ file WRITE setFile NOTIFY subjectChanged)
    Q_PROPERTY(QString title READ title WRITE setTitle NOTIFY subjectChanged)
    /* Changes when the title does: what was kept is then made again. */
    Q_PROPERTY(QString revision READ revision WRITE setRevision NOTIFY subjectChanged)
    Q_PROPERTY(bool playing READ playing WRITE setPlaying NOTIFY playingChanged)
    /* Being made, nothing to show yet. */
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)

public:
    struct Clip;
    struct Job;

    explicit TemplatePreviewItem(QQuickItem *parent = nullptr);
    ~TemplatePreviewItem() override;

    QString file() const { return m_file; }
    void setFile(const QString &file);
    QString title() const { return m_title; }
    void setTitle(const QString &title);
    QString revision() const { return m_revision; }
    void setRevision(const QString &revision);
    bool playing() const { return m_playing; }
    void setPlaying(bool playing);
    bool loading() const { return m_loading; }

signals:
    void subjectChanged();
    void playingChanged();
    void loadingChanged();

private:
    void restart();
    void begin();
    void stop();
    void tick();
    void setLoading(bool loading);

    QString m_file, m_title, m_revision, m_key;
    bool m_playing = false;
    bool m_loading = false;
    std::shared_ptr<Clip> m_clip;
    std::shared_ptr<Job> m_job;
    QTimer m_delay; /* the mouse only passing over starts nothing */
    QTimer m_tick;
    QElapsedTimer m_clock;
    qint64 m_held = 0; /* ms waited for frames */
    int m_shown = -1;
};
