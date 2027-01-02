#pragma once

#include "flux-workspace-widgets.h"
#include "title-assets.h"
#include "title-localization.h"

#include <QHash>

namespace fxm::ui {

inline flux::workspace::DockTitleBar::Texts dock_texts()
{
    return {fxm_tr("OBSTitles.FloatPanel"), fxm_tr("OBSTitles.ClosePanel"),
            fxm_tr("OBSTitles.DragToMoveThePanelDoubleClickTooltip")};
}

/* The editor's docks as the panels of the suite: titles, edges and tabs with
 * their icons (flux-workspace-widgets.h). */
struct DockChrome {
    static void install(QMainWindow *window)
    {
        flux::workspace::DockChrome::install(window, dock_texts(), [](const QDockWidget *dock) {
            static const QHash<QString, const char *> icons{
                {QStringLiteral("FluxMotionProjectDock"), "folder.svg"},
                {QStringLiteral("FluxMotionToolsDock"), "tool-select.svg"},
                {QString::fromUtf8(kGraphicPropertiesDockObjectName), "graphic.svg"},
                {QString::fromUtf8(kThreeDSceneDockObjectName), "layer-type-camera.svg"},
                {QString::fromUtf8(kLayerPropertiesDockObjectName), "inspector-all.svg"},
                {QString::fromUtf8(kEffectsDockObjectName), "lightning.svg"},
                {QString::fromUtf8(kEffectsPresetsDockObjectName), "star.svg"},
                {QString::fromUtf8(kStylesDockObjectName), "columns.svg"},
                {QString::fromUtf8(kTimelineDockObjectName), "timeline-modes.svg"},
                {QString::fromUtf8(kPrerenderDockObjectName), "play.svg"},
                {QString::fromUtf8(kEditorAudioDockObjectName), "sound.svg"}};
            const char *name = icons.value(dock->objectName(), nullptr);
            return name ? flux::workspace::tab_icon(fxm_icon(name),
                              fxm_icon(name, flux::theme::workspace_color("@accent_bright", flux::theme::kMotionAccent)))
                        : QIcon();
        });
    }
};

} // namespace fxm::ui
