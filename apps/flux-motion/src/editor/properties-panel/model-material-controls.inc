/* Materials of a Custom model that brings its own (Material Options).
 *
 * The rows of the panel then show the material picked in the list, with the
 * layer's changes over what the model file has. Only what is changed is kept
 * on the layer (Layer::object3d_material_edits), by the material's name. */

namespace {

/* As btn_material_maps_: diffuse, specular, metallic, roughness, normal,
 * emission. A model file has no emission strength map. */
struct ModelMapSlot {
    std::optional<std::string> ObjectMaterialEdit::*edit;
    std::string fxm::object3d::ModelMaterial::*map;
    const char *name;
};

constexpr std::array<ModelMapSlot, 6> kModelMapSlots {{
    {&ObjectMaterialEdit::diffuse_map, &fxm::object3d::ModelMaterial::diffuse_map, "OBSTitles.Diffuse"},
    {&ObjectMaterialEdit::specular_map, &fxm::object3d::ModelMaterial::specular_map, "OBSTitles.Specular"},
    {&ObjectMaterialEdit::metallic_map, &fxm::object3d::ModelMaterial::metallic_map, "OBSTitles.Metallic"},
    {&ObjectMaterialEdit::roughness_map, &fxm::object3d::ModelMaterial::roughness_map, "OBSTitles.Roughness"},
    {&ObjectMaterialEdit::normal_map, &fxm::object3d::ModelMaterial::normal_map, "OBSTitles.Normal"},
    {&ObjectMaterialEdit::emission_map, &fxm::object3d::ModelMaterial::emission_map, "OBSTitles.Emission"}}};

/* The menu of a map button. `scene`, for an emission, is a check mark. */
struct MapMenu {
    QAction *scene = nullptr;
    QAction *choose = nullptr;
    QAction *remove = nullptr;
};

MapMenu fill_map_menu(QMenu &menu, bool has_map, bool may_be_scene, bool is_scene)
{
    MapMenu out;
    if (may_be_scene) {
        out.scene = menu.addAction(fxm_tr("OBSTitles.EmissionScene"));
        out.scene->setCheckable(true);
        out.scene->setChecked(is_scene);
        menu.addSeparator();
    }
    out.choose = menu.addAction(has_map ? fxm_tr("OBSTitles.ChooseAnotherMap")
                                        : fxm_tr("OBSTitles.ChooseAMap"));
    if (has_map)
        out.remove = menu.addAction(fxm_tr("OBSTitles.RemoveMap"));
    return out;
}

bool model_material_glows(const fxm::object3d::ModelMaterial &material)
{
    return material.has_emission || !material.emission_map.empty();
}

QColor model_material_color(const fxm::object3d::ModelMaterial &material)
{
    return QColor::fromRgba(0xFF000000u | (material.has_diffuse_color
        ? fxm::object3d::shown_color(material.diffuse_color, material.diffuse_edited || material.srgb_colors)
        : 0xFFFFFFu));
}

QColor model_material_emission(const fxm::object3d::ModelMaterial &material)
{
    return QColor::fromRgba(0xFF000000u | (material.has_emission
        ? fxm::object3d::shown_color(material.emission_color,
                                     material.emission_color_edited || material.srgb_colors)
        : 0xFFFFFFu));
}

/* The picture of a material, or its colour. */
QIcon model_material_icon(const fxm::object3d::ModelMaterial &material)
{
    constexpr int kSide = 32;
    const std::string &map = material.diffuse_map.empty() ? material.emission_map
                                                          : material.diffuse_map;
    QPixmap pixmap(kSide, kSide);
    if (!map.empty()) {
        const QString path = QString::fromUtf8(map.c_str());
        const QString key = QStringLiteral("fxm-material-icon|%1|%2").arg(path).arg(
            QFileInfo(path).lastModified().toMSecsSinceEpoch());
        if (QPixmapCache::find(key, &pixmap))
            return QIcon(pixmap);
        QImageReader reader(path);
        reader.setScaledSize(QSize(kSide, kSide));
        const QImage image = reader.read();
        if (!image.isNull()) {
            pixmap = QPixmap::fromImage(image);
            QPixmapCache::insert(key, pixmap);
            return QIcon(pixmap);
        }
    }
    pixmap.fill(model_material_color(material));
    return QIcon(pixmap);
}

} // namespace

bool PropertiesPanel::editing_model_material() const
{
    return layer_ && fxm::object3d::layer_uses_model_materials(*layer_);
}

bool PropertiesPanel::shown_model_material(fxm::object3d::ModelMaterial &out,
                                           bool from_file) const
{
    if (!editing_model_material())
        return false;
    const fxm::object3d::ModelInfo info = from_file
        ? fxm::object3d::read_model_info(layer_->object3d_model_path,
                                         layer_->object3d_model_object)
        : fxm::object3d::read_layer_model_info(*layer_);
    for (const fxm::object3d::ModelMaterial &material : info.materials) {
        if (material.has_material && material.material_name == model_material_name_) {
            out = material;
            return true;
        }
    }
    return false;
}

void PropertiesPanel::edit_model_material(
    const std::function<void(ObjectMaterialEdit &)> &change)
{
    fxm::object3d::ModelMaterial known;
    if (!shown_model_material(known))
        return; /* not in the file any more */
    auto &edits = layer_->object3d_material_edits;
    auto found = std::find_if(edits.begin(), edits.end(), [this](const ObjectMaterialEdit &edit) {
        return edit.name == model_material_name_;
    });
    if (found == edits.end()) {
        edits.emplace_back();
        found = std::prev(edits.end());
        found->name = model_material_name_;
    }
    change(*found);
    if (found->empty())
        edits.erase(found);
}

void PropertiesPanel::choose_model_material_map(std::size_t slot, QToolButton *button)
{
    if (slot >= kModelMapSlots.size())
        return;
    const ModelMapSlot &info = kModelMapSlots[slot];
    fxm::object3d::ModelMaterial material, file;
    if (!shown_model_material(material) || !shown_model_material(file, true)) {
        load_values();
        return;
    }
    const std::string layer_id = layer_->id;
    const auto same_layer = [this, layer_id]() {
        return layer_ && layer_->id == layer_id && !loading_values_;
    };
    const QString current = QString::fromUtf8((material.*info.map).c_str());
    if (!current.isEmpty() || slot == 5) {
        QMenu menu(this);
        const MapMenu actions = fill_map_menu(menu, !current.isEmpty(), slot == 5, material.emission_scene);
        QAction *choose = actions.choose, *remove = actions.remove;
        QAction *picked = menu.exec(button->mapToGlobal(QPoint(0, button->height())));
        if (picked && picked == actions.scene && same_layer()) {
            const bool on = actions.scene->isChecked();
            edit_model_material([on](ObjectMaterialEdit &edit) { edit.emission_scene = on; });
            if (on)
                layer_->material_accepts_lights = true;
            load_values();
            emit property_changed(true);
            return;
        }
        if (picked && picked == remove && same_layer()) {
            edit_model_material([&](ObjectMaterialEdit &edit) {
                if ((file.*info.map).empty()) {
                    (edit.*info.edit).reset();
                    if (slot == 0 && edit.color == 0xFFFFFFFFu)
                        edit.color.reset(); /* came with the map, below */
                } else {
                    edit.*info.edit = std::string();
                }
            });
            load_values();
            emit property_changed(true);
            return;
        }
        if (picked != choose) {
            load_values();
            return;
        }
    }
    const QString path = QFileDialog::getOpenFileName(
        this, fxm_tr("OBSTitles.ChooseMap").arg(fxm_tr(info.name)),
        current.isEmpty() ? QString() : QFileInfo(current).absolutePath(),
        QStringLiteral("Images (*.png *.jpg *.jpeg *.bmp *.tif *.tiff *.webp);;All files (*)"));
    if (path.isEmpty() || !same_layer()) {
        load_values();
        return;
    }
    edit_model_material([&](ObjectMaterialEdit &edit) {
        edit.*info.edit = path.toUtf8().toStdString();
        /* A map multiplies its value: at zero it would not show, and a
         * picture over the old colour would be tinted by it. */
        if (slot == 0 && material.diffuse_map.empty())
            edit.color = 0xFFFFFFFFu;
        if (slot == 1 && material.specular <= 0.0)
            edit.specular = 1.0;
        if (slot == 2 && (!material.has_metallic || material.metallic <= 0.0))
            edit.metallic = 1.0;
        if (slot == 3 && material.roughness <= 0.0)
            edit.roughness = 1.0;
        if (slot == 5 && (!model_material_glows(material) || material.emission_strength <= 0.0))
            edit.emission_strength = 1.0;
    });
    layer_->material_accepts_lights = true;
    load_values();
    emit property_changed(true);
}

void PropertiesPanel::build_model_material_controls(QFormLayout *form)
{
    list_model_materials_ = new QListWidget(material_options_box_);
    list_model_materials_->setIconSize(QSize(16, 16));
    list_model_materials_->setUniformItemSizes(true);
    list_model_materials_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_model_materials_->setAccessibleName(fxm_tr("OBSTitles.ModelMaterials"));
    list_model_materials_->setStyleSheet(fxm_themed(QStringLiteral(
        "QListWidget{color:@text;background:@input;border:1px solid @border;border-radius:4px;}"
        "QListWidget::item{padding:3px 6px;}"
        "QListWidget::item:selected{background:@selection;color:@bright;}")));
    form->addRow(list_model_materials_);

    btn_reset_model_material_ = new QPushButton(material_options_box_);
    btn_reset_model_material_->setFixedHeight(24);
    form->addRow(btn_reset_model_material_);

    row_model_material_color_ = new QWidget(material_options_box_);
    auto *layout = new QHBoxLayout(row_model_material_color_);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(4);
    btn_model_material_color_ = new fxm::ui::PaintSwatchButton(row_model_material_color_);
    btn_model_material_color_->setProperty("fxmPreserveButtonMetrics", true);
    btn_model_material_color_->setFixedHeight(24);
    btn_model_material_color_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    btn_model_material_color_->setCursor(Qt::PointingHandCursor);
    btn_model_material_color_->setAccessibleName(fxm_tr("OBSTitles.Diffuse"));
    btn_model_material_map_ = new QToolButton(row_model_material_color_);
    btn_model_material_map_->setIcon(fxm_icon("image.svg"));
    btn_model_material_map_->setCheckable(true);
    btn_model_material_map_->setFixedSize(24, 20);
    layout->addWidget(btn_model_material_color_, 1);
    layout->addWidget(btn_model_material_map_, 0, Qt::AlignVCenter);

    connect(list_model_materials_, &QListWidget::currentItemChanged, this,
            [this](QListWidgetItem *item, QListWidgetItem *) {
                if (!item || loading_values_) return;
                model_material_name_ = item->data(Qt::UserRole).toByteArray().toStdString();
                refresh_material_preview();
            });
    connect(btn_reset_model_material_, &QPushButton::clicked, this, [this]() {
        if (!layer_ || loading_values_) return;
        auto &edits = layer_->object3d_material_edits;
        const auto kept = std::remove_if(edits.begin(), edits.end(),
            [this](const ObjectMaterialEdit &edit) { return edit.name == model_material_name_; });
        if (kept == edits.end()) return;
        edits.erase(kept, edits.end());
        load_values();
        emit property_changed(true);
    });
    connect(btn_model_material_color_, &QPushButton::clicked, this, [this]() {
        fxm::object3d::ModelMaterial material;
        if (loading_values_ || !shown_model_material(material)) return;
        const std::string layer_id = layer_->id;
        const QColor picked = fxm_pick_color(model_material_color(material), this,
                                             fxm_tr("OBSTitles.Diffuse"));
        if (!picked.isValid() || !layer_ || layer_->id != layer_id) return;
        edit_model_material([&](ObjectMaterialEdit &edit) {
            edit.color = 0xFF000000u | static_cast<uint32_t>(picked.rgb());
        });
        emit property_changed(true);
    });
    connect(btn_model_material_map_, &QToolButton::clicked, this,
            [this]() { choose_model_material_map(0, btn_model_material_map_); });
}

void PropertiesPanel::refresh_model_material_list()
{
    const QSignalBlocker blocker(list_model_materials_);
    struct Entry {
        QByteArray name;
        QString text;
        QIcon icon;
        bool missing = false;
    };
    std::vector<Entry> entries;
    for (const fxm::object3d::ModelMaterial &material :
         fxm::object3d::read_layer_model_info(*layer_).materials) {
        const QByteArray name = QByteArray::fromStdString(material.material_name);
        if (!material.has_material ||
            std::any_of(entries.begin(), entries.end(),
                        [&name](const Entry &entry) { return entry.name == name; }))
            continue;
        const bool edited = fxm::object3d::find_material_edit(*layer_, material.material_name);
        QString text = QString::fromUtf8(name);
        entries.push_back({name, edited ? fxm_tr("OBSTitles.ModelMaterialEdited").arg(text) : text,
                           model_material_icon(material), false});
    }
    const std::size_t in_file = entries.size();
    for (const ObjectMaterialEdit &edit : layer_->object3d_material_edits) {
        const QByteArray name = QByteArray::fromStdString(edit.name);
        if (std::none_of(entries.begin(), entries.begin() + std::ptrdiff_t(in_file),
                         [&name](const Entry &entry) { return entry.name == name; }))
            entries.push_back({name, fxm_tr("OBSTitles.ModelMaterialMissing")
                                         .arg(QString::fromUtf8(name)), QIcon(), true});
    }
    const QByteArray wanted = QByteArray::fromStdString(model_material_name_);
    int current = 0;
    while (list_model_materials_->count() > int(entries.size()))
        delete list_model_materials_->takeItem(list_model_materials_->count() - 1);
    for (int i = 0; i < int(entries.size()); ++i) {
        const Entry &entry = entries[std::size_t(i)];
        QListWidgetItem *item = list_model_materials_->item(i);
        if (!item)
            item = new QListWidgetItem(list_model_materials_);
        item->setText(entry.text);
        item->setIcon(entry.icon);
        item->setData(Qt::UserRole, entry.name);
        QFont font = list_model_materials_->font();
        font.setItalic(entry.missing);
        item->setFont(font);
        item->setToolTip(entry.missing ? fxm_tr("OBSTitles.ModelMaterialMissingTooltip")
                                       : QString::fromUtf8(entry.name));
        if (entry.name == wanted)
            current = i;
    }
    if (!entries.empty()) {
        model_material_name_ = entries[std::size_t(current)].name.toStdString();
        list_model_materials_->setCurrentRow(current);
    }
    const int rows = std::clamp(int(entries.size()), 1, 7);
    const int row = entries.empty() ? 24 : list_model_materials_->sizeHintForRow(0);
    list_model_materials_->setFixedHeight(rows * row + 2 * list_model_materials_->frameWidth() + 2);
}

/* The rows of the panel for the picked material, or back to the layer's. */
void PropertiesPanel::refresh_model_material_controls(bool from_model, bool lit)
{
    if (!list_model_materials_)
        return;
    material_form_->setRowVisible(list_model_materials_, from_model);
    material_form_->setRowVisible(btn_reset_model_material_, from_model);
    material_form_->setRowVisible(row_model_material_color_, from_model);
    if (material_appearance_slot_ && from_model)
        material_appearance_slot_->setVisible(false);
    /* A model's materials have no keyframes. */
    for (QPushButton *button : {btn_kf_material_specular_, btn_kf_material_metallic_,
                                btn_kf_material_roughness_, btn_kf_material_alpha_,
                                btn_kf_material_ior_, btn_kf_material_emissive_color_,
                                btn_kf_material_emissive_intensity_})
        if (button) /* its arrows follow it */
            button->setVisible(!from_model);
    if (btn_material_maps_[6])
        btn_material_maps_[6]->setVisible(!from_model);
    {
        /* A file's glow goes further than the layer's slider. */
        const QSignalBlocker blocker(spn_material_emissive_intensity_);
        spn_material_emissive_intensity_->setMaximum(from_model ? 1000.0 : 16.0);
    }
    if (!from_model)
        return;

    refresh_model_material_list();
    const bool edited = fxm::object3d::find_material_edit(*layer_, model_material_name_);
    fxm::object3d::ModelMaterial material;
    const bool present = shown_model_material(material);
    btn_reset_model_material_->setText(present ? fxm_tr("OBSTitles.ResetModelMaterial")
                                               : fxm_tr("OBSTitles.RemoveModelMaterialEdits"));
    btn_reset_model_material_->setEnabled(edited);

    const auto show = [](QDoubleSpinBox *spin, double value) {
        const QSignalBlocker blocker(spin);
        spin->setValue(value);
    };
    show(spn_material_specular_, material.specular);
    show(spn_material_metallic_, material.has_metallic ? material.metallic : 0.0);
    show(spn_material_roughness_, material.roughness);
    show(spn_material_alpha_, material.has_alpha ? material.alpha : 1.0);
    show(spn_material_ior_, material.has_ior ? material.ior : 1.5);
    show(spn_material_normal_strength_, material.normal_strength * 100.0);
    show(spn_material_emissive_intensity_,
         model_material_glows(material) ? material.emission_strength : 0.0);
    style_color_button(btn_model_material_color_, model_material_color(material).rgba());
    btn_model_material_color_->setText(QString());
    style_color_button(btn_material_emissive_color_, model_material_emission(material).rgba());
    btn_material_emissive_color_->setText(QString());
    for (std::size_t i = 0; i < kModelMapSlots.size(); ++i) {
        QToolButton *button = i == 0 ? btn_model_material_map_ : btn_material_maps_[i];
        if (!button)
            continue;
        const QString path = QString::fromUtf8((material.*kModelMapSlots[i].map).c_str());
        const QString name = fxm_tr(kModelMapSlots[i].name);
        const bool scene = i == 5 && material.emission_scene;
        button->setChecked(scene || !path.isEmpty());
        button->setToolTip(scene ? fxm_tr("OBSTitles.EmissionSceneTooltip")
                           : path.isEmpty() ? fxm_tr("OBSTitles.AddNamedMap").arg(name)
                                          : fxm_tr("OBSTitles.NamedMapFile").arg(name, path));
        button->setEnabled(present);
    }
    row_model_material_color_->setEnabled(present);
    for (QWidget *control : std::initializer_list<QWidget *> {
             spn_material_alpha_, spn_material_specular_, spn_material_metallic_,
             spn_material_roughness_, spn_material_ior_, spn_material_normal_strength_,
             btn_material_emissive_color_, spn_material_emissive_intensity_}) {
        QWidget *row = control->parentWidget();
        const bool on = present && (lit || control == spn_material_alpha_);
        row->setEnabled(on);
        if (QWidget *label = material_form_->labelForField(row))
            label->setEnabled(on);
    }
}
