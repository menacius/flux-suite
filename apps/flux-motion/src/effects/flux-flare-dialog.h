#pragma once

/* The Flux Flare designer: edits the object stack of a Lens Flare effect with
 * a live preview rendered by the same code as the compositor. */

#include "flux-flare.h"

#include <QDialog>
#include <QImage>
#include <QTimer>

#include <functional>
#include <memory>
#include <vector>

class QLabel;
class QListWidget;
class QPushButton;
class QToolButton;
class QVBoxLayout;

namespace fxm::flare {

/* The values that stay on the effect itself, so they can be keyframed. */
struct Globals {
    double brightness = 1.0;
    double scale = 1.0;
    double rotation = 0.0;
    double x = 0.3;
    double y = 0.34;
    uint32_t tint = 0xFFFFFFFF;
};

/* What the preview shows behind and around the flare. The layer box is given in
 * canvas coordinates normalised to 0..1. */
struct PreviewContext {
    QImage background;
    QImage foreground;   /* the layers above the flare's layer */
    QSize canvas = QSize(1920, 1080);
    QPointF origin = QPointF(0.0, 0.0);
    QPointF axis_x = QPointF(1.0, 0.0);
    QPointF axis_y = QPointF(0.0, 1.0);
    double opacity = 1.0;
    int blend_mode = 0;
    double time = 0.0;
    LensState lens;      /* the effect's lens, applied to the preview */
};

/* Presets the user saved, read from the application data folder. */
std::vector<Definition> user_presets();

class FlareDialog final : public QDialog {
public:
    FlareDialog(const Definition &definition, const Globals &globals,
                const PreviewContext &context, QWidget *parent = nullptr);
    ~FlareDialog() override;

    const Definition &definition() const { return state_.definition; }
    const Globals &globals() const { return state_.globals; }

private:
    class Painter;
    class Preview;
    struct State {
        Definition definition;
        Globals globals;
    };
    struct Row;

    QWidget *build_top_bar();
    QWidget *build_stack_panel();
    QWidget *build_parameter_panel();
    QWidget *build_browser_panel();

    void rebuild_stack();
    void rebuild_object_page();
    void rebuild_global_page();
    void rebuild_preset_grid();
    void refresh_all();
    void refresh_preview();
    void refresh_stack_thumbnail(int index);

    /* Every edit goes through here; history entries are recorded once the
     * value has been left alone for a moment. */
    void edited();
    void commit_history();
    void restore(int history_index);

    Object *selected_object();
    void select_object(int index);
    void add_object(ObjectType type);
    void apply_preset(const Definition &preset);
    void save_preset();
    void import_preset();
    void export_preset();
    void paste_preset();

    State state_;
    PreviewContext context_;
    std::unique_ptr<Painter> painter_;
    std::vector<State> history_;
    int history_index_ = 0;
    int selected_ = 0;
    int solo_ = -1;
    bool loading_ = false;
    bool show_background_ = true;
    double animation_time_ = 0.0;
    QTimer history_timer_;
    QTimer preview_timer_;
    QTimer animation_timer_;
    QTimer thumbnail_timer_;

    Preview *preview_ = nullptr;
    QListWidget *stack_ = nullptr;
    QLabel *stack_title_ = nullptr;
    QLabel *preset_name_ = nullptr;
    QToolButton *undo_ = nullptr;
    QToolButton *redo_ = nullptr;
    QWidget *object_host_ = nullptr;
    QWidget *global_host_ = nullptr;
    QListWidget *folders_ = nullptr;
    QListWidget *presets_ = nullptr;
};

} // namespace fxm::flare
