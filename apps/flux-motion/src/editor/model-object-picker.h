#pragma once

#include "blend-file.h"
#include "layer-transform-3d.h"
#include "object3d-mesh.h"
#include "title-data.h"
#include "title-localization.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QQuaternion>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QVector3D>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

/* Custom 3D models from Blender scenes: which objects make the model, and
 * which of the scene's lights and cameras are added to the title. */
struct ModelSelection {
    /* Chosen objects, one per line; empty for the whole scene. */
    std::string objects;
    std::vector<fxm::object3d::blend::SceneLight> lights;
    std::vector<fxm::object3d::blend::SceneCamera> cameras;
    int render_width = 1920, render_height = 1080;
};

/* Asks with a checklist in three folding categories. `selection.objects`
 * preselects; lights and cameras start unchecked. Returns false when the
 * user cancels. Files that offer nothing to choose (OBJ) return true. */
inline bool choose_model_contents(QWidget *parent, const QString &path, ModelSelection &selection)
{
    namespace blend = fxm::object3d::blend;
    const std::string current = selection.objects;
    selection = ModelSelection();
    if (!fxm::object3d::model_has_objects(path.toStdString()))
        return true;
    const blend::SceneListing listing = blend::list_objects(path);
    if (!listing.error.empty() || listing.objects.empty())
        return true; /* reading the model reports the problem */
    selection.render_width = listing.render_width;
    selection.render_height = listing.render_height;
    if (listing.objects.size() == 1 && listing.lights.empty() && listing.cameras.empty()) {
        if (listing.objects.front().hidden_in_render)
            selection.objects = listing.objects.front().name;
        return true;
    }

    QDialog dialog(parent);
    dialog.setWindowTitle(fxm_tr("OBSTitles.Object3DChooseObjectTitle"));
    dialog.resize(460, 520);
    auto *layout = new QVBoxLayout(&dialog);
    auto *prompt = new QLabel(fxm_tr("OBSTitles.Object3DChooseObjectPrompt")
                                  .arg(QFileInfo(path).fileName()), &dialog);
    prompt->setWordWrap(true);
    layout->addWidget(prompt);
    auto *tree = new QTreeWidget(&dialog);
    tree->setColumnCount(2);
    tree->setHeaderHidden(true);
    tree->header()->setStretchLastSection(false);
    tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    layout->addWidget(tree, 1);

    const QLocale locale;
    auto category = [&](const char *key, std::size_t count) {
        auto *item = new QTreeWidgetItem(tree);
        item->setText(0, fxm_tr(key).arg(static_cast<qulonglong>(count)));
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable | Qt::ItemIsAutoTristate);
        item->setFirstColumnSpanned(true);
        item->setCheckState(0, Qt::Unchecked);
        return item;
    };
    auto row = [](QTreeWidgetItem *parent_item, const std::string &name, const QString &detail,
                  bool checked, int index) {
        auto *item = new QTreeWidgetItem(parent_item);
        item->setText(0, QString::fromStdString(name));
        item->setText(1, detail);
        item->setForeground(1, QBrush(QColor(150, 150, 150)));
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
        item->setCheckState(0, checked ? Qt::Checked : Qt::Unchecked);
        item->setData(0, Qt::UserRole, index);
        return item;
    };
    auto with_hidden = [](QString detail, bool hidden) {
        return hidden ? detail + QStringLiteral(" · ") + fxm_tr("OBSTitles.Object3DHiddenInRender")
                      : detail;
    };

    const QStringList wanted = QString::fromStdString(current).split(QLatin1Char('\n'),
                                                                    Qt::SkipEmptyParts);
    QTreeWidgetItem *objects = category("OBSTitles.Object3DObjectsCategory", listing.objects.size());
    for (std::size_t i = 0; i < listing.objects.size(); ++i) {
        const blend::SceneObject &o = listing.objects[i];
        QString detail = o.is_text
            ? fxm_tr("OBSTitles.Object3DTextObject")
            : fxm_tr("OBSTitles.Object3DObjectTriangles")
                  .arg(locale.toString(static_cast<qulonglong>(o.triangle_count)));
        QTreeWidgetItem *item = row(objects, o.name, with_hidden(detail, o.hidden_in_render),
            wanted.isEmpty() ? !o.hidden_in_render
                             : wanted.contains(QString::fromStdString(o.name)),
            static_cast<int>(i));
        if (!o.skipped_modifiers.empty()) {
            const QString note = fxm_tr("OBSTitles.Object3DSkippedModifiers")
                                     .arg(QString::fromStdString(o.skipped_modifiers));
            item->setText(1, item->text(1) + QStringLiteral(" ⚠"));
            item->setToolTip(0, note);
            item->setToolTip(1, note);
        }
    }
    QTreeWidgetItem *lights = nullptr;
    if (!listing.lights.empty()) {
        lights = category("OBSTitles.Object3DLightsCategory", listing.lights.size());
        for (std::size_t i = 0; i < listing.lights.size(); ++i) {
            const blend::SceneLight &l = listing.lights[i];
            const char *kind = l.kind == blend::SceneLight::Kind::Sun ? "OBSTitles.Object3DSunLight"
                : l.kind == blend::SceneLight::Kind::Spot ? "OBSTitles.Object3DSpotLight"
                : l.kind == blend::SceneLight::Kind::Area ? "OBSTitles.Object3DAreaLight"
                                                          : "OBSTitles.Object3DPointLight";
            row(lights, l.name, with_hidden(fxm_tr(kind), l.hidden_in_render), false,
                static_cast<int>(i));
        }
    }
    QTreeWidgetItem *cameras = nullptr;
    if (!listing.cameras.empty()) {
        cameras = category("OBSTitles.Object3DCamerasCategory", listing.cameras.size());
        for (std::size_t i = 0; i < listing.cameras.size(); ++i) {
            const blend::SceneCamera &c = listing.cameras[i];
            QString detail = c.orthographic
                ? fxm_tr("OBSTitles.Object3DOrthographicCamera")
                : QStringLiteral("%1 mm").arg(locale.toString(c.lens, 'f', 0));
            if (c.active)
                detail += QStringLiteral(" · ") + fxm_tr("OBSTitles.Object3DActiveCamera");
            row(cameras, c.name, with_hidden(detail, c.hidden_in_render), false,
                static_cast<int>(i));
        }
    }
    tree->expandAll();

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    auto update_ok = [buttons, objects]() {
        buttons->button(QDialogButtonBox::Ok)->setEnabled(objects->checkState(0) != Qt::Unchecked);
    };
    QObject::connect(tree, &QTreeWidget::itemChanged, &dialog, update_ok);
    update_ok();
    if (dialog.exec() != QDialog::Accepted)
        return false;

    QStringList names;
    bool whole = true;
    for (int i = 0; i < objects->childCount(); ++i) {
        const QTreeWidgetItem *item = objects->child(i);
        const auto &o = listing.objects[static_cast<std::size_t>(item->data(0, Qt::UserRole).toInt())];
        const bool checked = item->checkState(0) == Qt::Checked;
        if (checked)
            names << QString::fromStdString(o.name);
        whole = whole && checked != o.hidden_in_render;
    }
    selection.objects = whole ? std::string() : names.join(QLatin1Char('\n')).toStdString();
    auto checked_of = [](const QTreeWidgetItem *parent_item, const auto &source, auto &out) {
        for (int i = 0; parent_item && i < parent_item->childCount(); ++i) {
            const QTreeWidgetItem *item = parent_item->child(i);
            if (item->checkState(0) == Qt::Checked)
                out.push_back(source[static_cast<std::size_t>(item->data(0, Qt::UserRole).toInt())]);
        }
    };
    checked_of(lights, listing.lights, selection.lights);
    checked_of(cameras, listing.cameras, selection.cameras);
    return true;
}

/* How the chosen part of a scene is named in the editor. */
inline QString model_object_label(const std::string &objects)
{
    if (objects.empty())
        return fxm_tr("OBSTitles.Object3DWholeScene");
    const QStringList names =
        QString::fromStdString(objects).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    return names.size() == 1 ? names.front()
                             : fxm_tr("OBSTitles.Object3DObjectCount").arg(names.size());
}

/* Adds the chosen lights and cameras to the title, placed around the model
 * layer as they stand around the objects in the scene, and reports what
 * could not be brought in (lights over the limit, missing textures). */
inline void import_model_scene(QWidget *parent, Title &title, const Layer &model,
                               const fxm::object3d::ModelInfo &info,
                               const ModelSelection &selection, double time)
{
    namespace blend = fxm::object3d::blend;
    QStringList notes;
    const double largest = std::max({info.size_x, info.size_y, info.size_z, 1.0e-9});
    const double per_unit = fxm::object3d::kModelBaseSize / largest; /* layer pixels */
    const QMatrix4x4 world = fxm::transform3d::layer_world_matrix(title, model, time);
    const double world_per_unit = per_unit * std::max(1.0e-6, static_cast<double>(
        world.mapVector(QVector3D(1.0f, 0.0f, 0.0f)).length()));
    auto point = [&](const std::array<double, 3> &p) {
        return world.map(QVector3D(static_cast<float>((p[0] - info.center_x) * per_unit),
                                   static_cast<float>((p[1] - info.center_y) * per_unit),
                                   static_cast<float>((p[2] - info.center_z) * per_unit)));
    };
    auto direction = [&](const std::array<double, 3> &d) {
        return world.mapVector(QVector3D(static_cast<float>(d[0]), static_cast<float>(d[1]),
                                         static_cast<float>(d[2]))).normalized();
    };
    const QVector3D centre = world.map(QVector3D(0.0f, 0.0f, 0.0f));
    auto set = [](AnimatedProperty &property, double value) {
        property.keyframes.clear();
        property.static_value = value;
    };

    /* Brightness as it falls on the model; the strongest light is 100 %. */
    auto irradiance = [&](const blend::SceneLight &l) {
        if (l.kind == blend::SceneLight::Kind::Sun)
            return l.energy;
        const double dx = l.position[0] - info.center_x, dy = l.position[1] - info.center_y,
                     dz = l.position[2] - info.center_z;
        return l.energy / (4.0 * 3.14159265358979323846 *
                           std::max(1.0e-6, dx * dx + dy * dy + dz * dz));
    };
    double strongest = 0.0;
    for (const auto &l : selection.lights)
        strongest = std::max(strongest, irradiance(l));
    auto light_count = std::count_if(title.layers.begin(), title.layers.end(), [](const auto &layer) {
        return layer && layer->type == LayerType::Light;
    });
    int left_out = 0;
    for (const blend::SceneLight &source : selection.lights) {
        if (light_count >= 4) {
            ++left_out;
            continue;
        }
        const TitleLightType type = source.kind == blend::SceneLight::Kind::Sun ? TitleLightType::Parallel
            : source.kind == blend::SceneLight::Kind::Spot ? TitleLightType::Spot
                                                           : TitleLightType::Point;
        std::shared_ptr<Layer> layer = make_light_layer(title, type);
        layer->name = source.name;
        layer->light.name = source.name;
        const QVector3D at = point(source.position);
        layer->position.static_value = {at.x(), at.y()};
        layer->position.static_value.z = at.z();
        layer->position_z.static_value = at.z();
        layer->position_3d.static_value = {at.x(), at.y(), at.z()};
        const QVector3D aim = direction(source.direction) * 1000.0f;
        layer->light.target.static_value = {aim.x(), aim.y(), aim.z()};
        set(layer->light.color_r, (source.color >> 16) & 0xFFu);
        set(layer->light.color_g, (source.color >> 8) & 0xFFu);
        set(layer->light.color_b, source.color & 0xFFu);
        set(layer->light.intensity,
            strongest > 0.0 ? 100.0 * irradiance(source) / strongest : 0.0);
        layer->light.falloff = TitleLightFalloff::None;
        if (type == TitleLightType::Spot) {
            set(layer->light.cone_angle, std::clamp(source.spot_angle, 0.1, 179.0));
            set(layer->light.cone_feather, std::clamp(source.spot_blend * 100.0, 0.0, 100.0));
        }
        title.add_layer(layer);
        ++light_count;
    }
    if (left_out)
        notes << fxm_tr("OBSTitles.Object3DLightLimit").arg(left_out);

    std::string render_camera;
    for (const blend::SceneCamera &source : selection.cameras) {
        TitleCamera camera;
        camera.id = TitleDataStore::make_uuid();
        camera.name = source.name;
        camera.use_canvas_default = false;
        /* The framing of Blender's render, kept whole on the title canvas. */
        const double render = static_cast<double>(selection.render_width) /
                              std::max(1, selection.render_height);
        const double canvas = static_cast<double>(title.width) / std::max(1, title.height);
        const bool horizontal = source.sensor_fit == 1 || (source.sensor_fit == 0 && render >= 1.0);
        const double extent = source.orthographic
            ? source.ortho_scale
            : (source.sensor_fit == 2 ? source.sensor_height : source.sensor_width) /
                  std::max(1.0, source.lens);
        const QVector3D forward = direction(source.forward);
        QVector3D at = point(source.position);
        const float reach = std::max(10.0f, QVector3D::dotProduct(centre - at, forward));
        /* Lens shift moves the view sideways: exact for an orthographic
         * camera, and at the model's distance for a perspective one. */
        const QVector3D view_up = (direction(source.up) -
            forward * QVector3D::dotProduct(direction(source.up), forward)).normalized();
        const QVector3D right = QVector3D::crossProduct(forward, view_up);
        const double span = extent * (source.orthographic ? world_per_unit : reach);
        at += right * static_cast<float>(source.shift_x * span) +
              view_up * static_cast<float>(source.shift_y * span);
        const QVector3D target = at + forward * reach;
        set(camera.position_x, at.x());
        set(camera.position_y, at.y());
        set(camera.position_z, at.z());
        camera.position_3d.static_value = {at.x(), at.y(), at.z()};
        set(camera.target_x, target.x());
        set(camera.target_y, target.y());
        set(camera.target_z, target.z());
        camera.target_3d.static_value = {target.x(), target.y(), target.z()};
        /* Roll: turn the default up around the view axis onto Blender's. */
        QVector3D up(0.0f, -1.0f, 0.0f);
        if (std::abs(QVector3D::dotProduct(forward, up)) > 0.999f)
            up = QVector3D(0.0f, 0.0f, -1.0f);
        up = (up - forward * QVector3D::dotProduct(up, forward)).normalized();
        QVector3D wanted = direction(source.up);
        wanted = (wanted - forward * QVector3D::dotProduct(wanted, forward)).normalized();
        const float roll = std::atan2(QVector3D::dotProduct(QVector3D::crossProduct(up, wanted), forward),
                                      QVector3D::dotProduct(up, wanted));
        const QVector3D angles = QQuaternion::fromAxisAndAngle(
            forward, roll * 180.0f / 3.14159265f).toEulerAngles();
        set(camera.rotation_x, angles.x());
        set(camera.rotation_y, angles.y());
        set(camera.rotation_z, angles.z());

        const double height = horizontal ? extent / render : extent;
        const double width = height * render;
        const double shown = canvas >= render ? height : width / canvas;
        if (source.orthographic) {
            camera.projection = CameraProjection::Orthographic;
            set(camera.projection_mode, 1.0);
            set(camera.zoom, title.height / std::max(1.0e-6, shown * world_per_unit));
        } else {
            /* shown is the view height at distance 1. */
            set(camera.field_of_view, 2.0 * std::atan(shown / 2.0) * 180.0 / 3.14159265358979323846);
            set(camera.focal_length, title.height / std::max(1.0e-6, shown));
        }
        set(camera.near_clip, std::max(0.1, source.clip_start * world_per_unit));
        set(camera.far_clip, std::max(1000.0, source.clip_end * world_per_unit));
        if (render_camera.empty() || source.active)
            render_camera = camera.id;
        title.cameras.push_back(std::move(camera));
    }
    if (!render_camera.empty()) {
        if (title.active_camera.is_animated()) {
            title.active_camera.set(time, render_camera);
        } else {
            title.active_camera.static_value = render_camera;
            title.active_camera_id = render_camera;
        }
    }

    if (!info.missing_textures.empty()) {
        QStringList files;
        for (const std::string &name : info.missing_textures)
            files << QString::fromStdString(name);
        notes << fxm_tr("OBSTitles.Object3DMissingTextures").arg(files.mid(0, 12).join(QStringLiteral(", ")));
    }
    if (!notes.isEmpty())
        QMessageBox::information(parent, fxm_tr("OBSTitles.Object3DChooseObjectTitle"),
                                 notes.join(QStringLiteral("\n\n")));
}
