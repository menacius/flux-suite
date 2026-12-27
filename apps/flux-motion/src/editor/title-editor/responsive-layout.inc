/* ══════════════════════════════════════════════════════════════════
 *  Responsive layout commands
 *
 *  Stack and Table containers are Group layers with an active
 *  LayerLayout::container. These commands create them, add cells and
 *  backgrounds, and keep table children in distinct cells when layers are
 *  dropped into a table. The solver itself runs in on_title_modified().
 * ══════════════════════════════════════════════════════════════════ */

static void set_layer_fill_argb(Layer &layer, uint32_t argb)
{
    layer.fill_color = argb;
    layer.fill_type = 0;
    layer.fill_color_a.static_value = (argb >> 24) & 0xFF;
    layer.fill_color_r.static_value = (argb >> 16) & 0xFF;
    layer.fill_color_g.static_value = (argb >> 8) & 0xFF;
    layer.fill_color_b.static_value = argb & 0xFF;
}

static int table_layer_index(const Title &title, const std::string &id)
{
    for (int i = 0; i < static_cast<int>(title.layers.size()); ++i)
        if (title.layers[i] && title.layers[i]->id == id)
            return i;
    return -1;
}

/* Children are stored directly below their group in the bottom -> top list.
 * front=true inserts at the bottom of the group's children (backgrounds),
 * otherwise directly under the group row (top-most child). */
static void insert_table_child(Title &title, const std::string &table_id,
                               const std::shared_ptr<Layer> &layer, bool front)
{
    const int group_index = table_layer_index(title, table_id);
    if (group_index < 0) {
        title.layers.push_back(layer);
        return;
    }
    int index = group_index;
    if (front) {
        for (int i = group_index - 1; i >= 0; --i) {
            const auto &candidate = title.layers[i];
            if (!candidate || candidate->parent_id != table_id)
                break;
            index = i;
        }
    }
    title.layers.insert(title.layers.begin() + index, layer);
}

std::shared_ptr<Layer> TitleEditor::make_table_text_cell(const Layer &table,
                                                         const std::string &text,
                                                         int row, int column)
{
    /* Reuse the style of an existing cell so added rows/columns match. */
    std::shared_ptr<Layer> layer;
    const Layer *style_source = nullptr;
    for (auto it = title_->layers.rbegin(); it != title_->layers.rend(); ++it) {
        const auto &candidate = *it;
        if (!candidate || candidate->parent_id != table.id ||
            candidate->type != LayerType::Text ||
            candidate->layout.item.role != LayoutItemRole::Flow)
            continue;
        style_source = candidate.get();
        if (candidate->layout.item.column == column && row > 0 &&
            candidate->layout.item.row > 0)
            break; /* prefer a body cell in the same column */
    }
    if (style_source) {
        layer = std::make_shared<Layer>(*style_source);
        layer->id = TitleDataStore::make_uuid();
        layer->layout.has_resolved_position = false;
        layer->layout.pins.clear();
        layer->external_bindings.clear();
        layer->expose_text = false;
    } else {
        layer = create_basic_layer(LayerType::Text, QString());
        if (!layer)
            return nullptr;
        layer->font_size = 36;
        layer->font_size_prop.static_value = 36.0;
        set_text_layer_direction_defaults(*layer, true, false);
    }
    layer->name = unique_layer_name(text);
    layer->parent_id = table.id;
    layer->in_time = table.in_time;
    layer->out_time = table.out_time;
    layer->text_content = text;
    layer->rich_text = rich_text_document_from_layer_defaults(*layer);
    rich_text_document_replace_text(layer->rich_text, layer->text_content);
    rich_text_document_sync_layer_mirrors(*layer);
    layer->layout.item = LayoutItem {};
    layer->layout.item.row = row;
    layer->layout.item.column = column;
    return layer;
}

std::shared_ptr<Layer> TitleEditor::make_table_shape(const Layer &table,
                                                     const std::string &name,
                                                     uint32_t argb)
{
    auto layer = create_basic_layer(LayerType::Shape, QString::fromStdString(name));
    if (!layer)
        return nullptr;
    layer->name = unique_layer_name(name);
    layer->parent_id = table.id;
    layer->in_time = table.in_time;
    layer->out_time = table.out_time;
    layer->shape_type = ShapeType::Rectangle;
    layer->stroke_fill_type = 0;
    layer->stroke_width = 0.0f;
    layer->stroke_width_prop.static_value = 0.0;
    set_layer_fill_argb(*layer, argb);
    layer->layout.item = LayoutItem {};
    return layer;
}

void TitleEditor::insert_table_layer(int rows, int columns)
{
    insert_table_in_frame(rows, columns, QPointF(), QSizeF());
}

void TitleEditor::create_box_layer_from_canvas(LayerType type, const QRectF &rect,
                                               const QPointF &canvas_pt, bool has_size)
{
    if (!title_ || !tools_sidebar_)
        return;
    const QRectF frame = rect.normalized();
    const bool drawn = has_size && frame.width() >= 24.0 && frame.height() >= 24.0;
    const QPointF center = drawn ? frame.center() : canvas_pt;
    if (type == LayerType::Group) {
        insert_table_in_frame(tools_sidebar_->table_rows(), tools_sidebar_->table_columns(),
                              center, drawn ? frame.size() : QSizeF());
        return;
    }
    if (type != LayerType::Chart)
        return;
    auto layer = create_basic_layer(LayerType::Chart, QString());
    if (!layer)
        return;
    layer->chart_type = tools_sidebar_->selected_chart_type();
    if (layer->chart_type == ChartType::Pie || layer->chart_type == ChartType::Donut)
        layer->chart_legend_enabled = true;
    layer->position.static_value = {center.x(), center.y()};
    if (drawn) {
        layer->rect_width = static_cast<float>(frame.width());
        layer->rect_height = static_cast<float>(frame.height());
        layer->size.static_value = {frame.width(), frame.height()};
        /* Small charts keep their proportions instead of losing the plot. */
        const double scale = std::clamp(std::min(frame.width() / 900.0,
                                                 frame.height() / 480.0), 0.4, 1.0);
        for (AnimatedProperty *property :
             {&layer->chart_font_size, &layer->chart_padding, &layer->chart_margin_left,
              &layer->chart_margin_top, &layer->chart_margin_right,
              &layer->chart_margin_bottom})
            property->static_value *= scale;
    }
    title_->add_layer(layer);
    layers_->refresh();
    timeline_->set_title(title_);
    on_layer_selected(layer->id);
    force_next_title_visual_update();
    on_title_modified();
}

void TitleEditor::choose_object3d_model()
{
    const QString path = QFileDialog::getOpenFileName(
        this, fxm_tr("OBSTitles.Object3DOpenModelTitle"), last_object3d_model_dir_,
        fxm_tr("OBSTitles.Object3DOpenModelFilter"));
    if (path.isEmpty()) {
        /* Nothing chosen: go back to the tool that was active before. */
        if (tools_sidebar_ && current_editor_tool_ != EditorTool::Object3D)
            activate_editor_tool(current_editor_tool_);
        else if (tools_sidebar_)
            tools_sidebar_->activate_selection_tool();
        return;
    }
    last_object3d_model_dir_ = QFileInfo(path).absolutePath();
    /* A Blender scene: its objects, lights and cameras to bring in. */
    ModelSelection selection;
    if (!choose_model_contents(this, path, selection)) {
        if (tools_sidebar_)
            tools_sidebar_->activate_selection_tool();
        return;
    }
    const std::string object = selection.objects;
    const fxm::object3d::ModelInfo info =
        fxm::object3d::read_model_info(path.toStdString(), object);
    if (!info.loaded) {
        QMessageBox::warning(this, fxm_tr("OBSTitles.Object3DOpenModelTitle"),
                             fxm_tr("OBSTitles.Object3DModelNotLoaded")
                                 .arg(QFileInfo(path).fileName(),
                                      QString::fromStdString(info.error)));
        if (tools_sidebar_)
            tools_sidebar_->activate_selection_tool();
        return;
    }
    pending_object3d_model_path_ = path;
    pending_object3d_model_object_ = object;
    pending_object3d_model_selection_ = std::make_shared<ModelSelection>(std::move(selection));
    current_editor_tool_ = EditorTool::Object3D;
    if (canvas_)
        canvas_->set_object3d_tool_active(
            Object3DPrimitive::Custom,
            QVector3D(static_cast<float>(info.size_x), static_cast<float>(info.size_y),
                      static_cast<float>(info.size_z)));
}

void TitleEditor::create_object3d_layer_from_canvas(Object3DPrimitive primitive,
                                                    const QVector3D &center,
                                                    const QVector3D &drawn_size,
                                                    int axis, bool has_size)
{
    if (!title_)
        return;
    const bool custom = primitive == Object3DPrimitive::Custom;
    if (custom && pending_object3d_model_path_.isEmpty())
        return;
    fxm::object3d::ModelInfo info;
    if (custom)
        info = fxm::object3d::read_model_info(pending_object3d_model_path_.toStdString(),
                                              pending_object3d_model_object_);

    QString name;
    switch (primitive) {
    case Object3DPrimitive::Cube: name = fxm_tr("OBSTitles.Object3DCube"); break;
    case Object3DPrimitive::Sphere: name = fxm_tr("OBSTitles.Object3DSphere"); break;
    case Object3DPrimitive::Cylinder: name = fxm_tr("OBSTitles.Object3DCylinder"); break;
    case Object3DPrimitive::Cone: name = fxm_tr("OBSTitles.Object3DCone"); break;
    case Object3DPrimitive::Torus: name = fxm_tr("OBSTitles.Object3DTorus"); break;
    case Object3DPrimitive::Pyramid: name = fxm_tr("OBSTitles.Object3DPyramid"); break;
    case Object3DPrimitive::Plane: name = fxm_tr("OBSTitles.Object3DPlane"); break;
    case Object3DPrimitive::CurvedScreen: name = fxm_tr("OBSTitles.Object3DCurvedScreen"); break;
    case Object3DPrimitive::Custom:
        name = pending_object3d_model_object_.empty()
                || pending_object3d_model_object_.find('\n') != std::string::npos
            ? QFileInfo(pending_object3d_model_path_).completeBaseName()
            : QString::fromStdString(pending_object3d_model_object_);
        break;
    }
    auto layer = create_basic_layer(LayerType::Object3D, name);
    if (!layer)
        return;
    layer->object3d_primitive = primitive;
    layer->object3d_axis = std::clamp(axis, 0, 2);

    /* Size: as drawn, or a default that fits the canvas. A model keeps its
     * proportions; a plane is flat along its axis. */
    QVector3D size = drawn_size;
    if (!has_size) {
        const float side = static_cast<float>(
            std::clamp(std::min(title_->width, title_->height) * 0.3, 40.0, 400.0));
        size = QVector3D(side, side, side);
        if (custom) {
            const double largest = std::max({info.size_x, info.size_y, info.size_z, 1.0e-9});
            size = QVector3D(static_cast<float>(side * info.size_x / largest),
                             static_cast<float>(side * info.size_y / largest),
                             static_cast<float>(side * info.size_z / largest));
        }
        if (primitive == Object3DPrimitive::Plane) {
            if (layer->object3d_axis == 0) size.setX(1.0f);
            else if (layer->object3d_axis == 1) size.setY(1.0f);
            else size.setZ(1.0f);
        }
    }
    if (primitive == Object3DPrimitive::CurvedScreen) {
        /* Upright, its width across what was drawn; a scene is what it shows. */
        layer->material_emissive_scene = true;
        layer->fill_color = 0xFF101014u;
        set_channel_statics(*layer, false, layer->fill_color);
        if (!has_size) {
            /* A 16:9 picture fits along the curve. */
            const double half = layer->object3d_arc_angle * 3.14159265358979 / 360.0;
            const double width = std::clamp(title_->width * 0.45, 40.0, 1600.0);
            size.setX(static_cast<float>(width));
            size.setY(static_cast<float>(width * half / std::sin(half) * 9.0 / 16.0));
        } else if (layer->object3d_axis == 0) {
            size.setX(size.z());
            layer->rotation_y.static_value = 90.0;
        }
        layer->object3d_axis = 1;
        size.setZ(static_cast<float>(size.x() * fxm::object3d::curved_screen_depth(layer->object3d_arc_angle)));
    }
    size = QVector3D(std::max(1.0f, size.x()), std::max(1.0f, size.y()),
                     std::max(1.0f, size.z()));

    layer->shape_type = ShapeType::Rectangle;
    set_layer_all_corner_radii(*layer, 0.0f);
    layer->outline_enabled = false;
    layer->stroke_width = 0.0f;
    layer->stroke_width_prop.static_value = 0.0;
    layer->lock_aspect_ratio = false;
    layer->origin_x = 0.5f;
    layer->origin_y = 0.5f;
    layer->origin_prop.static_value = {0.5, 0.5};
    layer->rect_width = size.x();
    layer->rect_height = size.y();
    layer->size.static_value = {size.x(), size.y()};
    layer->geometry_extrusion_enabled = true;
    layer->geometry_extrusion_direction = 1;
    layer->geometry_extrusion_depth.static_value = size.z();
    layer->geometry_bevel_enabled = false;
    if (custom) {
        /* A model's box is fixed to its own proportions; the drawn size
         * becomes a uniform Scale. */
        fxm::object3d::apply_model_base_size(*layer, info);
        const double base = std::max({static_cast<double>(layer->rect_width),
                                      static_cast<double>(layer->rect_height),
                                      layer->geometry_extrusion_depth.static_value,
                                      1.0e-6});
        const double wanted = std::max({static_cast<double>(size.x()),
                                        static_cast<double>(size.y()),
                                        static_cast<double>(size.z())});
        const double factor = std::clamp(wanted / base, 0.01, 1000.0);
        layer->scale_lock = true;
        layer->scale.static_value = {factor, factor, factor};
    }
    layer->position.static_value = {center.x(), center.y()};
    layer->position.static_value.z = center.z();
    layer->position_z.static_value = center.z();
    set_layer_dimension_mode_preserving_position_track(*layer, LayerDimensionMode::ThreeD);
    /* A new layer may already be 3D, in which case its 3D track was not
     * rebuilt from the position above. */
    layer->position_3d.static_value = {center.x(), center.y(), center.z()};
    layer->depth_mode = LayerDepthMode::Automatic;
    layer->depth_test = true;
    layer->write_to_depth = true;
    if (custom) {
        layer->object3d_model_path =
            QDir::toNativeSeparators(pending_object3d_model_path_).toStdString();
        layer->object3d_model_object = pending_object3d_model_object_;
        /* The model's material from its MTL file or Blender scene. */
        fxm::object3d::apply_model_material(*layer, info);
        set_channel_statics(*layer, false, layer->fill_color);
    }

    title_->add_layer(layer);
    if (custom && pending_object3d_model_selection_) {
        /* Lights and cameras are added once, with the first layer drawn. */
        const std::shared_ptr<ModelSelection> selection =
            std::move(pending_object3d_model_selection_);
        pending_object3d_model_selection_.reset();
        import_model_scene(this, *title_, *layer, info, *selection, 0.0);
        if (title_props_)
            title_props_->set_title(title_);
    }
    layers_->refresh();
    timeline_->set_title(title_);
    on_layer_selected(layer->id);
    force_next_title_visual_update();
    on_title_modified();
}

void TitleEditor::insert_table_in_frame(int rows, int columns, const QPointF &center,
                                        const QSizeF &size)
{
    if (!title_)
        return;
    rows = std::clamp(rows, 1, 64);
    columns = std::clamp(columns, 1, 16);

    auto table = std::make_shared<Layer>();
    table->id = TitleDataStore::make_uuid();
    table->name = unique_layer_name("Table");
    table->type = LayerType::Group;
    table->group_collapsed = true;
    table->properties_expanded = false;
    table->in_time = 0.0;
    table->out_time = title_->duration;
    table->origin_x = 0.5f;
    table->origin_y = 0.5f;
    table->origin_prop.static_value = {0.5, 0.5};
    table->position.static_value = center.isNull()
        ? Vec2Value{title_->width * 0.5, title_->height * 0.5}
        : Vec2Value{center.x(), center.y()};
    const bool framed = !size.isEmpty();
    table->rect_width = framed ? static_cast<float>(size.width()) : 400.0f;
    table->rect_height = framed ? static_cast<float>(size.height()) : 200.0f;
    table->size.static_value = {table->rect_width, table->rect_height};
    LayoutContainer &c = table->layout.container;
    c.mode = LayoutContainerMode::Table;
    c.columns.assign(static_cast<std::size_t>(columns), LayoutTrack {});
    c.rows.assign(static_cast<std::size_t>(rows), LayoutTrack {});
    c.padding = {0.0, 0.0, 0.0, 0.0};
    c.cell_padding = {18.0, 8.0, 18.0, 8.0};
    c.column_gap = 0.0;
    c.row_gap = 2.0;
    c.cell_align_h = LayoutAlign::Start;
    c.cell_align_v = LayoutAlign::Center;
    if (framed) {
        /* A drawn table keeps the drawn frame and shares it between its cells. */
        c.width_sizing = LayoutContainerSizing::Fixed;
        c.height_sizing = LayoutContainerSizing::Fixed;
        for (auto *tracks : {&c.columns, &c.rows})
            for (LayoutTrack &track : *tracks) {
                track.sizing = LayoutTrackSizing::Fill;
                track.size = 1.0;
            }
    }

    std::vector<std::shared_ptr<Layer>> children;
    if (auto background = make_table_shape(*table, "Table background", 0xCC111827u)) {
        background->layout.item.role = LayoutItemRole::Background;
        children.push_back(background);
    }
    if (auto header = make_table_shape(*table, "Header background", 0xFF2563EBu)) {
        header->layout.item.role = LayoutItemRole::CellBackground;
        header->layout.item.row = 0;
        header->layout.item.column = 0;
        header->layout.item.column_span = columns;
        children.push_back(header);
    }
    for (int r = 0; r < rows; ++r) {
        for (int col = 0; col < columns; ++col) {
            const std::string text = r == 0
                ? "Header " + std::to_string(col + 1)
                : "Cell " + std::to_string(r) + "." + std::to_string(col + 1);
            auto cell = make_table_text_cell(*table, text, r, col);
            if (!cell)
                continue;
            children.push_back(cell);
            /* Temporarily expose the cell: make_table_text_cell copies the
             * style of the first cell into every following one. */
            title_->layers.push_back(cell);
        }
    }
    if (framed) {
        /* Text that fits the drawn rows. */
        const float font_size = static_cast<float>(
            std::clamp(size.height() / rows * 0.42, 12.0, 36.0));
        for (const auto &child : children) {
            if (!child || child->type != LayerType::Text)
                continue;
            child->font_size = static_cast<int>(std::lround(font_size));
            child->font_size_prop.static_value = child->font_size;
            child->rich_text = rich_text_document_from_layer_defaults(*child);
            rich_text_document_replace_text(child->rich_text, child->text_content);
            rich_text_document_sync_layer_mirrors(*child);
        }
    }
    /* Remove the temporary style-template entries, then insert in order. */
    title_->layers.erase(std::remove_if(title_->layers.begin(), title_->layers.end(),
                                        [&](const auto &layer) {
                                            return layer && layer->parent_id == table->id;
                                        }),
                         title_->layers.end());
    for (const auto &child : children)
        title_->layers.push_back(child);
    title_->layers.push_back(table);

    std::set<std::string> known;
    for (const auto &child : children)
        known.insert(child->id);
    known_table_children_[table->id] = std::move(known);

    layers_->refresh();
    timeline_->set_title(title_);
    synchronize_layer_selection({table->id});
    force_next_title_visual_update();
    on_title_modified();
}

void TitleEditor::create_layout_stack_from_selection(LayoutDirection direction)
{
    if (!title_)
        return;
    const auto selected_ids = selected_layer_ids_for_operation();
    if (selected_ids.empty())
        return;

    std::shared_ptr<Layer> group;
    if (selected_ids.size() == 1) {
        group = title_->find_layer(selected_ids.front());
        if (!group || group->type != LayerType::Group)
            return;
    } else {
        group_selected_layers();
        group = title_->find_layer(sel_layer_id_);
        if (!group || group->type != LayerType::Group)
            return;
    }

    /* A shape/image that already encloses the other children is the visual
     * backing of the composition: make it the stack Background so it keeps
     * covering the content when that content grows. */
    std::vector<std::shared_ptr<Layer>> children;
    for (const auto &layer : title_->layers)
        if (layer && layer->parent_id == group->id)
            children.push_back(layer);
    for (const auto &candidate : children) {
        if (!layer_type_uses_shape_geometry(candidate->type) &&
            !layer_type_is_image_like(candidate->type))
            continue;
        const QRectF candidate_bounds =
            editor_layer_canvas_bounds_for_grouping(title_, *candidate, playhead_);
        QRectF others;
        bool any = false;
        for (const auto &other : children) {
            if (other == candidate)
                continue;
            const QRectF b = editor_layer_canvas_bounds_for_grouping(title_, *other, playhead_);
            if (!b.isValid())
                continue;
            others = any ? others.united(b) : b;
            any = true;
        }
        if (any && candidate_bounds.adjusted(-2, -2, 2, 2).contains(others)) {
            candidate->layout.item.role = LayoutItemRole::Background;
            break;
        }
    }

    LayoutContainer &c = group->layout.container;
    c.mode = LayoutContainerMode::Stack;
    c.direction = direction;
    c.gap = 8.0;
    c.padding = {24.0, 16.0, 24.0, 16.0};
    c.width_sizing = LayoutContainerSizing::Hug;
    c.height_sizing = LayoutContainerSizing::Hug;
    c.align = LayoutAlign::Start;

    synchronize_layer_selection({group->id});
    force_next_title_visual_update();
    on_title_modified();
    update_layer_panels(group, playhead_);
}

void TitleEditor::handle_layout_structure_action(const QString &action,
                                                 const std::string &layer_id)
{
    if (!title_)
        return;
    auto table = title_->find_layer(layer_id);
    if (!table || table->type != LayerType::Group ||
        table->layout.container.mode != LayoutContainerMode::Table)
        return;
    LayoutContainer &c = table->layout.container;
    if (c.columns.empty()) c.columns.push_back(LayoutTrack {});
    if (c.rows.empty()) c.rows.push_back(LayoutTrack {});
    const int columns = c.column_count();
    const int rows = c.row_count();

    auto occupied = [this, &table](int row, int column, LayoutItemRole role) {
        for (const auto &layer : title_->layers) {
            if (!layer || layer->parent_id != table->id || layer->layout.item.role != role)
                continue;
            const LayoutItem &item = layer->layout.item;
            if (row >= item.row && row < item.row + std::max(1, item.row_span) &&
                column >= item.column && column < item.column + std::max(1, item.column_span))
                return true;
        }
        return false;
    };

    std::vector<std::shared_ptr<Layer>> created_top;
    std::vector<std::shared_ptr<Layer>> created_bottom;
    if (action == QLatin1String("table-add-row")) {
        c.rows.push_back(c.rows.empty() ? LayoutTrack {} : c.rows.back());
        for (int col = 0; col < columns; ++col)
            if (auto cell = make_table_text_cell(*table, "Cell", rows, col))
                created_top.push_back(cell);
    } else if (action == QLatin1String("table-add-column")) {
        c.columns.push_back(LayoutTrack {});
        for (const auto &layer : title_->layers) {
            /* Spanning header backgrounds grow with the table. */
            if (layer && layer->parent_id == table->id &&
                layer->layout.item.role == LayoutItemRole::CellBackground &&
                layer->layout.item.column == 0 &&
                layer->layout.item.column_span == columns)
                layer->layout.item.column_span = columns + 1;
        }
        for (int r = 0; r < rows; ++r)
            if (auto cell = make_table_text_cell(
                    *table, r == 0 ? "Header " + std::to_string(columns + 1) : "Cell", r, columns))
                created_top.push_back(cell);
    } else if (action == QLatin1String("table-fill-text")) {
        for (int r = 0; r < rows; ++r)
            for (int col = 0; col < columns; ++col)
                if (!occupied(r, col, LayoutItemRole::Flow))
                    if (auto cell = make_table_text_cell(*table, "Cell", r, col))
                        created_top.push_back(cell);
    } else if (action == QLatin1String("table-cell-backgrounds")) {
        for (int r = 0; r < rows; ++r)
            for (int col = 0; col < columns; ++col) {
                if (occupied(r, col, LayoutItemRole::CellBackground))
                    continue;
                auto shape = make_table_shape(*table, "Cell background", 0x33FFFFFFu);
                if (!shape) continue;
                shape->layout.item.role = LayoutItemRole::CellBackground;
                shape->layout.item.row = r;
                shape->layout.item.column = col;
                shape->layout.item.margin = {1.0, 1.0, 1.0, 1.0};
                created_bottom.push_back(shape);
            }
    } else if (action == QLatin1String("table-row-backgrounds")) {
        for (int r = 1; r < rows; r += 2) {
            if (occupied(r, 0, LayoutItemRole::CellBackground))
                continue;
            auto shape = make_table_shape(*table, "Row stripe", 0x1FFFFFFFu);
            if (!shape) continue;
            shape->layout.item.role = LayoutItemRole::CellBackground;
            shape->layout.item.row = r;
            shape->layout.item.column = 0;
            shape->layout.item.column_span = columns;
            created_bottom.push_back(shape);
        }
    } else {
        return;
    }

    auto &known = known_table_children_[table->id];
    for (const auto &layer : created_bottom) {
        insert_table_child(*title_, table->id, layer, true);
        known.insert(layer->id);
    }
    for (const auto &layer : created_top) {
        insert_table_child(*title_, table->id, layer, false);
        known.insert(layer->id);
    }

    layers_->refresh();
    timeline_->set_title(title_);
    synchronize_layer_selection({table->id});
    force_next_title_visual_update();
    on_title_modified();
    update_layer_panels(table, playhead_);
}

/* A layer that newly enters a table (drag and drop, Add to Group, paste)
 * moves to the first free cell instead of overlapping an existing cell.
 * Children that were already known keep their cells, so two layers placed
 * in one cell on purpose (e.g. label left + value right) stay together. */
void TitleEditor::reconcile_new_table_children(bool reset)
{
    if (!title_)
        return;
    std::unordered_map<std::string, std::set<std::string>> next;
    for (const auto &table : title_->layers) {
        if (!table || table->type != LayerType::Group ||
            table->layout.container.mode != LayoutContainerMode::Table)
            continue;
        std::set<std::string> &current = next[table->id];
        const auto known_it = known_table_children_.find(table->id);
        const bool known_table = !reset && known_it != known_table_children_.end();
        for (auto it = title_->layers.rbegin(); it != title_->layers.rend(); ++it) {
            const auto &child = *it;
            if (!child || child->parent_id != table->id)
                continue;
            current.insert(child->id);
            if (!known_table || known_it->second.count(child->id) ||
                child->layout.item.role != LayoutItemRole::Flow)
                continue;
            bool collides = false;
            for (const auto &other : title_->layers) {
                if (!other || other == child || other->parent_id != table->id ||
                    other->layout.item.role != LayoutItemRole::Flow ||
                    !known_it->second.count(other->id))
                    continue;
                if (other->layout.item.row == child->layout.item.row &&
                    other->layout.item.column == child->layout.item.column) {
                    collides = true;
                    break;
                }
            }
            if (!collides)
                continue;
            int row = 0, column = 0;
            fxm::layout::next_free_table_cell(*title_, *table, child->id, row, column);
            child->layout.item.row = row;
            child->layout.item.column = column;
            child->layout.item.row_span = 1;
            child->layout.item.column_span = 1;
            LayoutContainer &c = table->layout.container;
            if (c.rows.empty()) c.rows.push_back(LayoutTrack {});
            while (static_cast<int>(c.rows.size()) <= row)
                c.rows.push_back(c.rows.back());
            /* Treat it as known for the following children of this pass. */
            known_it->second.insert(child->id);
        }
    }
    known_table_children_ = std::move(next);
}
