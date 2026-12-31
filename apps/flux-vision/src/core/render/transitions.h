#pragma once

/* What transitions there are, for the program's list, and the source that
 * draws one between two scenes. */

#include "engine/sources/source.h"

#include <QString>
#include <QStringList>
#include <QVariantList>

#include <map>
#include <memory>
#include <mutex>
#include <string>

namespace flux::vision {

struct TransitionParam {
    QString key, label, type; /* "number", "choice", "toggle", "color" */
    double min = 0, max = 100, step = 1, value = 0;
    QString unit;
    QStringList options;
};
struct TransitionKind {
    QString id, name, group;
    QList<TransitionParam> params; /* at most 12 */
    QString shader; /* a plugin's: its file */
};

/* The built-in ones and the plugins'. */
const QList<TransitionKind> &transition_kinds();
const TransitionKind *transition_kind(const QString &id);
/* A plugin's: known from now on; false (with why) if its shader does not
 * compile. Before any rendering starts. */
bool add_transition_kind(const TransitionKind &kind, QString *error);

/* The pipelines, compiled when first drawn with. Render thread. */
class TransitionPipelines {
public:
    explicit TransitionPipelines(ID3D12Device *device);
    ID3D12RootSignature *root() const { return m_root.Get(); }
    /* Null when it does not compile. */
    ID3D12PipelineState *get(const QString &kind);

private:
    broadcaster::engine::ComPtr<ID3D12Device> m_device;
    broadcaster::engine::ComPtr<ID3D12RootSignature> m_root;
    std::map<QString, broadcaster::engine::ComPtr<ID3D12PipelineState>> m_pipelines;
};

class TransitionSource final : public broadcaster::engine::Source {
public:
    explicit TransitionSource(std::shared_ptr<TransitionPipelines> pipelines) : m_pipelines(std::move(pipelines)) {}

    /* What it shows next. A scene of 0: nothing on that side. */
    void set(const QString &kind, const QMap<QString, double> &values, broadcaster::engine::SceneId from,
             broadcaster::engine::SceneId to, double progress, double seconds);

    broadcaster::engine::SourceKind kind() const override { return broadcaster::engine::SourceKind::Plugin; }
    std::string status() const override { return {}; }
    std::vector<broadcaster::engine::SceneId> inputScenes() const override;
    void setInputs(std::vector<SceneInput> inputs) override { m_inputs = std::move(inputs); }
    bool addToGraph(broadcaster::engine::SourceFrameContext &frame,
                    broadcaster::engine::SourcePicture &picture) override;

private:
    std::shared_ptr<TransitionPipelines> m_pipelines;
    QString m_kind;
    float m_values[12] = {};
    broadcaster::engine::SceneId m_from = 0, m_to = 0;
    double m_progress = 0, m_seconds = 1;
    std::vector<SceneInput> m_inputs;
    /* The luma wipe's image. */
    int m_pattern = -1;
    broadcaster::engine::ComPtr<ID3D12Resource> m_luma;
};

} // namespace flux::vision
