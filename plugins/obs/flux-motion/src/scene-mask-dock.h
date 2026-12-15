#pragma once

#include <QDockWidget>

#include <memory>
#include <vector>

class QLabel;
class QScrollArea;
class QTimer;
class QVBoxLayout;
struct Title;
struct obs_source;

void open_scene_mask_source_controls(obs_source *source,
                                     const char *layer_id);

/* "Cameras & Masks" dock: camera selection with static previews for visible
 * multi-camera graphics, and live position/zoom controls for Scene Masks. */
class SceneMaskDock final : public QDockWidget {
public:
    struct MaskEntry;
    struct MaskCard;
    struct PreviewJob;

    explicit SceneMaskDock(QWidget *parent = nullptr);
    ~SceneMaskDock() override;

    void refresh();

private:
    void rebuild_cards(const std::vector<MaskEntry> &entries);
    void update_cards(const std::vector<MaskEntry> &entries);
    void build_camera_card(MaskCard &card, const MaskEntry &entry,
                           QVBoxLayout *outer);
    void build_mask_card(MaskCard &card, const MaskEntry &entry,
                         QVBoxLayout *outer);
    void queue_camera_previews(MaskCard &card,
                               const std::shared_ptr<Title> &title);
    void schedule_preview_job();

    QWidget *container_ = nullptr;
    QScrollArea *scroll_ = nullptr;
    QVBoxLayout *cards_layout_ = nullptr;
    QLabel *empty_label_ = nullptr;
    QTimer *refresh_timer_ = nullptr;
    std::vector<std::unique_ptr<MaskCard>> cards_;
    std::vector<PreviewJob> preview_jobs_;
    bool preview_job_scheduled_ = false;
};
