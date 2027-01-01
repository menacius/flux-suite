#pragma once

/* Draws a sequence at a frame (or a media item, or the angles of a multicam
 * clip side by side) with the Broadcaster's compositor: each clip is a source,
 * its effects the source's filters, its motion a layer's place; transitions,
 * adjustment clips and nested sequences are scenes.
 *
 * One thread uses it, the one that owns the context's frames. What it draws
 * comes from the project it is handed: nothing here is an edit's state, only
 * what costs to make again (open files, textures, sets). */

#include "../media/frame-reader.h"
#include "../model/project.h"
#include "transitions.h"

#include "engine/compositor.h"
#include "engine/d3d12/d3d12-context.h"

#include <QHash>
#include <QImage>

#include <functional>
#include <map>
#include <memory>
#include <set>

namespace flux::vision {

class FrameSource;

/* What Flux Motion draws, asked for as a picture of its own. */
struct TitleRequest {
    QString key;    /* of the clip that shows it: one session each */
    QString path;   /* a .fxmt or .fxmp; empty: the store's */
    QString title;
    QMap<QString, QString> settings; /* the clip's: "text.<layer>", "camera" */
    double time = 0;
    double until = 0;        /* when the clip ends, on the same clock; 0: not known */
    double fps = 25;
    int width = 0, height = 0;
    bool portrait = false;   /* its portrait design */
    bool wait = false, backwards = false;
    /* The pictures of the tracks it shows, by scene layer. */
    QMap<QString, FramePtr> inputs;
};
class TitlePictures {
public:
    virtual ~TitlePictures() = default;
    /* Render thread. wait: the exact one; else the latest there is, or null. */
    virtual FramePtr picture(const TitleRequest &request) = 0;
    virtual void prepare(const TitleRequest &) {}
};

struct Shot {
    enum class What {
        Sequence, /* id: its id; frame */
        Media,    /* id: a media item's; seconds */
        Angles,   /* id: a multicam item's; seconds; every angle in a grid */
    };
    What what = What::Sequence;
    Project project;
    QString id;
    qint64 frame = 0;
    double seconds = 0;
    int width = 0, height = 0;
    bool exact = true;      /* waits for every picture */
    bool playing = false;
    bool backwards = false;
    bool proxies = false;   /* the small copies of the files that have one */
    bool alpha = false;     /* premultiplied over nothing instead of over black */
};

class Renderer {
public:
    explicit Renderer(std::shared_ptr<broadcaster::engine::D3D12Context> context);
    ~Renderer();

    broadcaster::engine::D3D12Context &context() { return *m_context; }
    void setTitles(std::shared_ptr<TitlePictures> titles) { m_titles = std::move(titles); }

    /* A picture on its way back from the GPU. */
    struct Readback {
        broadcaster::engine::ComPtr<ID3D12Resource> buffer;
        std::uint64_t fence = 0;
        std::uint32_t width = 0, height = 0, pitch = 0;
    };
    struct Target {
        ID3D12Resource *texture = nullptr; /* RGBA8, resting as a pixel shader resource */
        Readback *readback = nullptr;
    };
    /* Submits it; the value the frame fence reaches when it is drawn. */
    std::uint64_t draw(const Shot &shot, const Target &target);
    /* Waits for it. bgra: blue first (else red). */
    bool collect(const Readback &readback, std::uint8_t *out, std::size_t stride, bool bgra);
    /* Both, for a still. Null when there is nothing to draw. */
    QImage image(const Shot &shot);

    /* Opens what comes within the next moments of playing. */
    void prepareAhead(const Shot &shot);
    /* Nothing is asked for now: textures of sizes that are gone go too. */
    void rest();
    /* What a file could not give, in a word; for the monitor. */
    QStringList problems() const { return m_problems; }

    /* The columns of the grid of so many angles. */
    static int gridColumns(int angles);

private:
    struct Build;
    struct Entry {
        broadcaster::engine::SourceId id = 0;
        std::shared_ptr<broadcaster::engine::Source> source;
        std::uint64_t used = 0; /* the draw */
    };
    struct Reader {
        QString path;
        std::unique_ptr<FrameReader> reader;
        double time = 0;
        std::uint64_t used = 0;
    };
    /* A scene read back for Flux Motion, and the last it gave. */
    struct Given {
        Readback readback;
        FramePtr frame;
        std::uint64_t used = 0;
    };
    struct SetState {
        qint64 frame = -1;
        int settled = 0;
    };

    std::uint32_t idOf(const QString &key);
    template <class T, class Make>
    std::pair<broadcaster::engine::SourceId, T *> source(const QString &key, const Make &make);
    FrameReader *reader(const QString &path, double time, bool playing);
    FramePtr still(const QString &path);
    FramePtr words(const QString &text, const QMap<QString, QString> &look, int width, int height);
    void retire();

    void buildShot(Build &build);
    broadcaster::engine::SceneId buildSequence(Build &build, const Sequence &sequence, double frame,
                                               const QString &prefix, int depth);
    std::optional<broadcaster::engine::Layer> trackItem(Build &build, const Sequence &sequence, const Track &track,
                                                        double frame, const QString &prefix, int depth);
    std::optional<broadcaster::engine::Layer> clipLayer(Build &build, const Sequence &sequence, const Track &track,
                                                        const Clip &clip, double frame, const QString &prefix,
                                                        int depth);
    broadcaster::engine::SourceId mediaSource(Build &build, const MediaItem &item, const Sequence &sequence,
                                              const Clip &clip, const Track *track, double frame,
                                              const QString &prefix, int depth);
    broadcaster::engine::SourceId fileSource(Build &build, const MediaItem &item, double time, const QString &key);
    broadcaster::engine::SourceId angleSource(Build &build, const MediaItem &item, int angle, double time,
                                              const QString &key, int depth);
    broadcaster::engine::SceneId trackScene(Build &build, const Sequence &sequence, qint64 track, double frame,
                                            const QString &prefix, int depth);
    std::vector<broadcaster::engine::VideoFilter> filters(Build &build, const QList<Effect> &effects, double time,
                                                          const Sequence &sequence, double frame,
                                                          const QString &prefix, int depth);
    void submit(Build &build, const Target &target);
    FramePtr sceneFrame(Build &build, broadcaster::engine::SceneId scene, int width, int height);

    std::shared_ptr<broadcaster::engine::D3D12Context> m_context;
    std::unique_ptr<broadcaster::engine::TexturePool> m_pool;
    std::unique_ptr<broadcaster::engine::CompositorPipelines> m_pipelines;
    std::unique_ptr<broadcaster::engine::Compositor> m_compositor;
    std::shared_ptr<TransitionPipelines> m_transitions;
    std::shared_ptr<TitlePictures> m_titles;

    std::map<QString, std::uint32_t> m_ids;
    std::uint32_t m_nextId = 1;
    std::map<QString, Entry> m_sources;
    std::map<broadcaster::engine::SourceId, broadcaster::engine::Source *> m_byId;
    std::vector<Reader> m_readers;
    std::map<QString, SetState> m_sets;
    std::map<broadcaster::engine::SceneId, Given> m_given;
    QHash<QString, FramePtr> m_stills, m_words;
    /* Sources gone, until the GPU has finished with their textures. */
    std::vector<std::pair<std::uint64_t, std::shared_ptr<broadcaster::engine::Source>>> m_graveyard;
    std::uint64_t m_draw = 0;
    QStringList m_problems;
};

} // namespace flux::vision
