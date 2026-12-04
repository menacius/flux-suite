        /* A non-modal tool window is kept alive by a local event loop. Unlike
         * Qt::Popup/QDialog::exec(), it does not grab the mouse, so gradient
         * handles can be dragged on the canvas while this panel remains open. */
        QDialog popup(this, Qt::Tool | Qt::FramelessWindowHint);
        popup.setModal(false);
        active_color_popup_ = &popup;
        QString popup_css = QStringLiteral(
            "QDialog{background:@panel@;border:1px solid @border@;}"
            "QToolButton#FxmSegment{color:@text@;background:@button@;border:1px solid @border@;border-radius:2px;padding:4px 10px;}"
            "QToolButton#FxmSegment:hover{background:@hover@;}"
            "QToolButton#FxmSegment:checked{background:@highlight@;color:@highlightedText@;border-color:@highlight@;}"
            "QToolButton#FxmSegment:disabled{color:@subtle@;}"
            "QLabel{color:@text@;font-size:11px;background:transparent;}"
            "QPushButton{color:@buttonText@;background:@button@;border:1px solid @border@;border-radius:2px;padding:3px 8px;font-size:11px;}"
            "QPushButton:hover{background:@hover@;}"
            "QSlider::groove:horizontal{height:12px;border:1px solid @border@;border-radius:2px;background:@section@;}"
            "QSlider::handle:horizontal{width:10px;margin:-3px 0;border:1px solid @border@;border-radius:2px;background:@text@;}"
            "QLineEdit,QSpinBox{color:@controlText@;background:@controlBg@;border:1px solid @border@;border-radius:2px;padding:2px 4px;selection-background-color:@highlight@;}"
            "QLineEdit:focus,QSpinBox:focus{border-color:@highlight@;}");
        popup_css.replace(QStringLiteral("@panel@"), panel_bg_name);
        popup_css.replace(QStringLiteral("@border@"), border_name);
        popup_css.replace(QStringLiteral("@text@"), panel_text_name);
        popup_css.replace(QStringLiteral("@button@"), button_bg_name);
        popup_css.replace(QStringLiteral("@highlight@"), highlight_name);
        popup_css.replace(QStringLiteral("@highlightedText@"), highlighted_text_name);
        popup_css.replace(QStringLiteral("@subtle@"), subtle_text_name);
        popup_css.replace(QStringLiteral("@buttonText@"), button_text_name);
        popup_css.replace(QStringLiteral("@hover@"), hover_bg_name);
        popup_css.replace(QStringLiteral("@section@"), section_bg_name);
        popup_css.replace(QStringLiteral("@controlText@"), control_text_name);
        popup_css.replace(QStringLiteral("@controlBg@"), control_bg_name);
        popup.setStyleSheet(popup_css);
        auto *root = new QVBoxLayout(&popup);
        root->setContentsMargins(8, 8, 8, 8);
        root->setSpacing(4);
        root->setSizeConstraint(QLayout::SetFixedSize);
        bool switch_target = false;
        auto *header = new fxm::ui::WindowDragHandle(&popup);
        header->setCursor(Qt::SizeAllCursor);
        auto *popup_header = new QHBoxLayout(header);
        popup_header->setContentsMargins(0, 0, 0, 0);
        popup_header->setSpacing(6);
        QList<QToolButton *> target_buttons;
        auto *target_switch = fxm::ui::make_segmented(
            header, {fxm_tr("OBSTitles.Fill"), fxm_tr("OBSTitles.Stroke")}, stroke ? 1 : 0,
            [this, stroke, &popup, &switch_target](int target) {
                if ((target == 1) == stroke) return;
                switch_target = true;
                remember_next_color_popup_position(popup.pos());
                popup.close();
            },
            &target_buttons);
        target_switch->setCursor(Qt::ArrowCursor);
        target_buttons[0]->setEnabled(btn_appearance_fill_color_ &&
                                      btn_appearance_fill_color_->isEnabled());
        target_buttons[1]->setEnabled(btn_appearance_stroke_color_ &&
                                      btn_appearance_stroke_color_->isEnabled() &&
                                      !btn_appearance_stroke_color_->isHidden());
        popup_header->addWidget(target_switch);
        popup_header->addStretch();
        auto *close_popup = new QToolButton(header);
        close_popup->setIcon(fxm_icon("x.svg"));
        close_popup->setToolTip(fxm_tr("OBSTitles.Close"));
        close_popup->setAutoRaise(true);
        close_popup->setCursor(Qt::ArrowCursor);
        close_popup->setFixedSize(22, 22);
        popup_header->addWidget(close_popup);
        root->addWidget(header);

        const int initial_paint_mode = paint_mode_of(stroke);
        int paint_mode = initial_paint_mode;
        /* Assigned once both pages exist. Runs only for user choices, so merely
         * opening the selector never edits the layer. */
        std::function<void(int)> select_paint_mode;
        root->addWidget(fxm::ui::make_segmented(
            &popup, {fxm_tr("OBSTitles.None"), fxm_tr("OBSTitles.Solid"), fxm_tr("OBSTitles.Gradient")},
            initial_paint_mode,
            [&select_paint_mode](int mode) {
                if (select_paint_mode) select_paint_mode(mode);
            }));
        auto *none_page = new QLabel(stroke ? fxm_tr("OBSTitles.NoColor") : fxm_tr("OBSTitles.NoColor"), &popup);
        none_page->setAlignment(Qt::AlignCenter);
        none_page->setFixedSize(320, 72);
        root->addWidget(none_page);
        bool live_visual_dirty = false;
        auto emit_live_visual_change = [&]() {
            if (loading_values_)
                return;
            live_visual_dirty = true;
            emit live_visual_changed();
        };

        auto style_main_swatch = [this, stroke, text_fill, text_edit_active, current_text_char_format]() {
            if (stroke) {
                const bool inline_stroke = layer_ &&
                    (layer_->type == LayerType::Text || layer_->type == LayerType::Clock ||
                     layer_->type == LayerType::Ticker);
                if (inline_stroke) {
                    const RichTextStroke &rich_stroke = current_text_char_format().stroke;
                    if (rich_stroke.fill.type == 1)
                        style_gradient_button(btn_appearance_stroke_color_, rich_stroke.fill);
                    else
                        style_color_button(btn_appearance_stroke_color_, rich_stroke.fill.color);
                    btn_appearance_stroke_color_->setText(QString());
                    if (btn_outline_color_)
                        style_color_button(btn_outline_color_, rich_stroke.fill.color);
                    return;
                }
                if (layer_->stroke_fill_type == 2)
                    style_gradient_button(btn_appearance_stroke_color_, layer_stroke_for_editor(*layer_).fill);
                else {
                    const double t = std::clamp(
                        playhead_ - layer_->in_time, 0.0,
                        std::max(0.0, layer_->out_time - layer_->in_time));
                    style_color_button(btn_appearance_stroke_color_,
                                       eval_stroke_color(*layer_, t));
                }
                btn_appearance_stroke_color_->setText(QString());
                if (btn_outline_color_) {
                    const double t = std::clamp(
                        playhead_ - layer_->in_time, 0.0,
                        std::max(0.0, layer_->out_time - layer_->in_time));
                    style_color_button(btn_outline_color_,
                                       eval_stroke_color(*layer_, t));
                }
            } else {
                if (text_fill) {
                    const RichTextCharFormat fmt = current_text_char_format();
                    if (fmt.fill.type == 1)
                        style_gradient_button(btn_appearance_fill_color_, fmt.fill);
                    else
                        style_color_button(btn_appearance_fill_color_, fmt.fill.color);
                    btn_appearance_fill_color_->setText(QString());
                    if (btn_text_color_) style_color_button(btn_text_color_, fmt.fill.color);
                    return;
                }
                const double t = std::clamp(playhead_ - layer_->in_time, 0.0,
                                            std::max(0.0, layer_->out_time - layer_->in_time));
                if (layer_->fill_type == 1)
                    style_gradient_button(btn_appearance_fill_color_, layer_fill_for_swatch(*layer_));
                else
                    style_color_button(btn_appearance_fill_color_,
                                       text_fill ? eval_text_color(*layer_, t) : eval_fill_color(*layer_, t));
                btn_appearance_fill_color_->setText(QString());
                if (text_fill && btn_text_color_) style_color_button(btn_text_color_, eval_text_color(*layer_, t));
                if (!text_fill && btn_fill_color_) style_color_button(btn_fill_color_, eval_fill_color(*layer_, t));
            }
        };
        auto update_main_swatch = [this, stroke, text_fill, local_time,
                                   current_text_char_format, style_main_swatch]() {
            style_main_swatch();
            refresh_none_swatches();
            if (!stroke || !layer_)
                return;
            /* Choosing a stroke paint can give the layer its first stroke
             * width, so the width field has to follow. */
            const bool text_like = layer_->type == LayerType::Text ||
                                   layer_->type == LayerType::Clock ||
                                   layer_->type == LayerType::Ticker;
            const double width = text_like
                ? current_text_char_format().stroke.width
                : (layer_->stroke_width_prop.is_animated()
                       ? layer_->stroke_width_prop.evaluate(local_time())
                       : layer_->stroke_width);
            for (QDoubleSpinBox *spin : {spn_appearance_stroke_width_, spn_outline_width_}) {
                if (!spin) continue;
                const QSignalBlocker blocker(spin);
                spin->setValue(width);
            }
        };
        auto apply_solid_color = [this, stroke, &emit_live_visual_change,
                                  update_main_swatch](const QColor &color) {
            if (!layer_ || loading_values_ || !color.isValid()) return;
            external_solid_apply_(stroke, color);
            update_main_swatch();
            emit_live_visual_change();
        };

        auto *solid_page = new QWidget(&popup);
        solid_page->setFixedWidth(320);
        auto *solid_layout = new QVBoxLayout(solid_page);
        solid_layout->setContentsMargins(0, 0, 0, 0);
        solid_layout->setSpacing(6);
        root->addWidget(solid_page);

        QColor initial = stroke
            ? color_from_argb(inline_text_stroke
                ? initial_inline_stroke.fill.color
                : eval_stroke_color(*layer_, local_time()))
            : color_from_argb(inline_text_fill
                ? initial_inline_fill.color
                : (text_fill ? eval_text_color(*layer_, local_time()) : eval_fill_color(*layer_, local_time())));
        QColor selected_color = initial.isValid() ? initial : QColor(Qt::white);
        bool solid_color_edited = false;
        bool closing_for_eyedropper = false;
        QStringList recent_color_hexes = fxm_load_recent_color_hexes();
        if (title_) {
            for (const auto &hex : title_->editor_recent_color_hexes) {
                const QString value = QString::fromStdString(hex);
                if (!recent_color_hexes.contains(value, Qt::CaseInsensitive))
                    recent_color_hexes << value;
            }
        }
        while (recent_color_hexes.size() > 16)
            recent_color_hexes.removeLast();

        auto color_hex = [](const QColor &color) {
            return color.alpha() < 255
                ? QStringLiteral("#%1%2%3%4")
                    .arg(color.red(), 2, 16, QLatin1Char('0'))
                    .arg(color.green(), 2, 16, QLatin1Char('0'))
                    .arg(color.blue(), 2, 16, QLatin1Char('0'))
                    .arg(color.alpha(), 2, 16, QLatin1Char('0'))
                    .toUpper()
                : color.name(QColor::HexRgb).toUpper();
        };
        auto parse_hex = [](const QString &text, QColor &color) {
            return properties_parse_color_hex(text, color);
        };
        auto swatch_style = [border_name, highlight_name](const QColor &color, int size,
                                                          bool current = false) {
            return QStringLiteral(
                "QPushButton{background:%1;border:%4px solid %2;border-radius:3px;"
                "min-width:%3px;min-height:%3px;max-width:%3px;max-height:%3px;padding:0;}")
                .arg(color.name(QColor::HexArgb), current ? highlight_name : border_name)
                .arg(size - (current ? 4 : 2))
                .arg(current ? 2 : 1);
        };

        auto request_eyedropper = [this, &popup, &closing_for_eyedropper, &paint_mode, stroke]() {
            /* Reuse the editor's canvas eyedropper; the selector reopens at the
             * same place once a colour has been picked. */
            closing_for_eyedropper = true;
            if (paint_mode != 2) {
                external_pick_solid_ = true;
                external_gradient_stop_index_ = -1;
            }
            external_gradient_layer_id_ = layer_ ? layer_->id : std::string();
            external_gradient_stroke_ = stroke;
            remember_next_color_popup_position(popup.pos());
            popup.accept();
            emit color_picker_tool_requested();
        };

        auto *solid_picker = new fxm::ui::ColorPicker(solid_page, 170);
        solid_picker->set_color(selected_color);
        solid_picker->set_original(selected_color);
        solid_picker->set_eyedropper(obs_icon("eyedropper.svg"), fxm_tr("OBSTitles.PickColor"),
                                     request_eyedropper);
        solid_layout->addWidget(solid_picker);

        solid_layout->addWidget(new QLabel(fxm_tr("OBSTitles.RecentColors"), solid_page));
        auto *recent_grid = new ResponsiveSwatchGrid(solid_page, 20, 4);
        std::vector<QPushButton *> recent_buttons;
        for (int i = 0; i < 16; ++i) {
            auto *button = new QPushButton(recent_grid);
            button->setFixedSize(20, 20);
            recent_grid->addSwatch(button);
            recent_buttons.push_back(button);
        }
        recent_grid->setFixedSize(320, 44);
        solid_layout->addWidget(recent_grid);

        auto update_recent_buttons = [&]() {
            const QString current = color_hex(selected_color);
            for (int i = 0; i < (int)recent_buttons.size(); ++i) {
                auto *button = recent_buttons[i];
                QColor color;
                if (i < recent_color_hexes.size() && parse_hex(recent_color_hexes[i], color)) {
                    button->setEnabled(true);
                    button->setStyleSheet(swatch_style(
                        color, 20, color_hex(color).compare(current, Qt::CaseInsensitive) == 0));
                    button->setToolTip(fxm_color_swatch_tooltip(fxm_tr("OBSTitles.RecentColors"), color, color_hex(color)));
                } else {
                    button->setEnabled(false);
                    button->setStyleSheet(QStringLiteral(
                        "QPushButton{background:%1;border:1px solid %2;border-radius:3px;"
                        "min-width:18px;min-height:18px;max-width:18px;max-height:18px;padding:0;}")
                        .arg(section_bg_name, border_name));
                    button->setToolTip(QString());
                }
            }
        };

        auto persist_recent_colors = [&]() {
            if (title_) {
                title_->editor_recent_color_hexes.clear();
                for (const QString &hex : recent_color_hexes)
                    title_->editor_recent_color_hexes.push_back(hex.toStdString());
            }
            fxm_save_recent_color_hexes(recent_color_hexes);
            update_recent_buttons();
            emit recent_colors_changed();
        };

        auto remove_recent_color_at = [&](int index) {
            if (index < 0 || index >= recent_color_hexes.size())
                return;
            recent_color_hexes.removeAt(index);
            persist_recent_colors();
        };

        /* Called once, when the selector closes: the list must not reorder
         * under the pointer while the user is choosing from it. */
        auto commit_recent_color = [&](const QColor &color) {
            if (!color.isValid() || color.alpha() <= 0)
                return;
            const QString hex = color_hex(color);
            for (int i = recent_color_hexes.size() - 1; i >= 0; --i) {
                if (recent_color_hexes[i].compare(hex, Qt::CaseInsensitive) == 0)
                    recent_color_hexes.removeAt(i);
            }
            recent_color_hexes.prepend(hex);
            while (recent_color_hexes.size() > 16)
                recent_color_hexes.removeLast();
            persist_recent_colors();
        };

        auto apply_and_sync_color = [&](const QColor &color, bool update_picker) {
            if (!color.isValid()) return;
            selected_color = color;
            solid_color_edited = true;
            if (update_picker)
                solid_picker->set_color(color);
            update_recent_buttons();
            apply_solid_color(color);
        };
        solid_picker->changed = [&apply_and_sync_color](const QColor &color) {
            apply_and_sync_color(color, false);
        };

        for (int i = 0; i < (int)recent_buttons.size(); ++i) {
            auto *button = recent_buttons[i];
            connect(button, &QPushButton::clicked, &popup, [i, &recent_color_hexes, &apply_and_sync_color, &parse_hex]() {
                QColor color;
                if (i < recent_color_hexes.size() && parse_hex(recent_color_hexes[i], color))
                    apply_and_sync_color(color, true);
            });
            button->setContextMenuPolicy(Qt::CustomContextMenu);
            connect(button, &QPushButton::customContextMenuRequested, &popup,
                    [this, i, button, &recent_color_hexes, &parse_hex, &remove_recent_color_at](const QPoint &pos) {
                QColor color;
                if (i >= recent_color_hexes.size() || !parse_hex(recent_color_hexes[i], color))
                    return;
                QMenu menu(button);
                QAction *add_action = menu.addAction(fxm_tr("OBSTitles.AddToLibrary"));
                QAction *delete_action = menu.addAction(fxm_tr("OBSTitles.Delete"));
                QAction *selected = menu.exec(button->mapToGlobal(pos));
                if (selected == add_action)
                    emit color_library_add_requested(color);
                else if (selected == delete_action)
                    remove_recent_color_at(i);
            });
        }
        connect(&popup, &QDialog::finished, &popup, [&](int) {
            if (!closing_for_eyedropper && solid_color_edited && paint_mode == 1)
                commit_recent_color(selected_color);
        });
        update_recent_buttons();

        auto *library_row = new QHBoxLayout;
        library_row->setSpacing(4);
        auto *swatches_combo = new QComboBox(solid_page);
        auto *add_to_library_button = new QPushButton(solid_page);
        add_to_library_button->setIcon(fxm_icon("add.svg"));
        add_to_library_button->setFixedSize(28, 24);
        add_to_library_button->setToolTip(fxm_tr("OBSTitles.AddToLibrary"));
        library_row->addWidget(swatches_combo, 1);
        library_row->addWidget(add_to_library_button);
        solid_layout->addLayout(library_row);
        connect(add_to_library_button, &QPushButton::clicked, &popup, [this, &selected_color]() {
            if (selected_color.isValid() && selected_color.alpha() > 0)
                emit color_library_add_requested(selected_color);
        });

        auto *swatches_scroll = new QScrollArea(solid_page);
        swatches_scroll->setWidgetResizable(true);
        swatches_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        swatches_scroll->setFrameShape(QFrame::NoFrame);
        swatches_scroll->setFixedHeight(92);
        auto *swatches_grid_widget = new ResponsiveSwatchGrid(swatches_scroll, 20, 4);
        swatches_scroll->setWidget(swatches_grid_widget);
        solid_layout->addWidget(swatches_scroll);
        auto swatch_libraries = std::make_shared<std::vector<PropertiesColorLibrary>>(properties_load_color_libraries());
        for (const auto &library : *swatch_libraries)
            swatches_combo->addItem(library.name);
        auto refresh_swatches_tab = [swatches_grid_widget, swatches_combo, swatch_libraries,
                                     color_hex, swatch_style, &apply_and_sync_color, &popup]() {
            swatches_grid_widget->clearSwatches();
            const int library_index = swatches_combo->currentIndex();
            if (library_index < 0 || library_index >= (int)swatch_libraries->size())
                return;
            const auto &colors = (*swatch_libraries)[library_index].colors;
            for (int i = 0; i < (int)colors.size(); ++i) {
                const auto entry = colors[i];
                auto *button = new QPushButton(swatches_grid_widget);
                button->setFixedSize(20, 20);
                button->setToolTip(fxm_color_swatch_tooltip(entry.name, entry.color, color_hex(entry.color)));
                button->setStyleSheet(swatch_style(entry.color, 20));
                connect(button, &QPushButton::clicked, &popup, [entry, &apply_and_sync_color]() {
                    apply_and_sync_color(entry.color, true);
                });
                swatches_grid_widget->addSwatch(button);
            }
        };
        connect(swatches_combo, QOverload<int>::of(&QComboBox::currentIndexChanged), &popup,
                [&refresh_swatches_tab](int) { refresh_swatches_tab(); });
        refresh_swatches_tab();

        auto *gradient_tab = new QWidget(&popup);
        gradient_tab->setFixedWidth(320);
        auto *gradient_layout = new QVBoxLayout(gradient_tab);
        gradient_layout->setContentsMargins(0, 0, 0, 0);
        gradient_layout->setSpacing(6);

        auto *preset_box = new QGroupBox(fxm_tr("OBSTitles.Presets"), gradient_tab);
        preset_box->setStyleSheet(QStringLiteral("QGroupBox{color:%1;background:%2;border:1px solid %3;"
                                "border-radius:2px;margin-top:15px;padding-top:8px;font-size:11px;}"
                                "QGroupBox::title{subcontrol-origin:margin;left:6px;padding:0 3px;background:%2;}")
                                .arg(panel_text_name, section_bg_name, border_name));
        auto *preset_layout = new QVBoxLayout(preset_box);
        preset_layout->setContentsMargins(6, 6, 6, 6);
        preset_layout->setSpacing(4);
        auto *preset_folders = new QWidget(preset_box);
        auto *preset_folders_layout = new QGridLayout(preset_folders);
        preset_folders_layout->setContentsMargins(0, 0, 0, 0);
        preset_folders_layout->setHorizontalSpacing(10);
        preset_folders_layout->setVerticalSpacing(4);
        const QStringList preset_groups = {fxm_tr("OBSTitles.Cloud"), fxm_tr("OBSTitles.Iridescent"),
                                           fxm_tr("OBSTitles.Pastels"), fxm_tr("OBSTitles.Neutrals")};
        for (int i = 0; i < preset_groups.size(); ++i) {
            auto *label = new QLabel(QStringLiteral("▸  📁  %1").arg(preset_groups[i]), preset_folders);
            label->setStyleSheet(QStringLiteral("QLabel{color:%1;background:transparent;font-size:11px;}").arg(panel_text_name));
            preset_folders_layout->addWidget(label, i / 2, i % 2);
        }
        // Keep presets compact: only the quick preset strip is shown.
        preset_folders->hide();
        auto *preset_category = new QComboBox(preset_box);
        preset_category->setAccessibleName(fxm_tr("OBSTitles.StylePresetCategory"));
        preset_layout->addWidget(preset_category);
        /* The library is long: show a few rows and scroll the rest. */
        auto *preset_scroll = new QScrollArea(preset_box);
        preset_scroll->setWidgetResizable(true);
        preset_scroll->setFrameShape(QFrame::NoFrame);
        preset_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        preset_scroll->setFixedHeight(3 * 28 + 2 * 4);
        preset_scroll->setStyleSheet(QStringLiteral("QScrollArea{background:transparent;}"));
        preset_scroll->viewport()->setAutoFillBackground(false);
        auto *preset_strip = new ResponsiveSwatchGrid(preset_box, 28, 4);
        preset_scroll->setWidget(preset_strip);
        preset_strip->setAutoFillBackground(false);
        preset_layout->addWidget(preset_scroll);
        auto *preset_actions = new QWidget(preset_box);
        auto *preset_actions_layout = new QHBoxLayout(preset_actions);
        preset_actions_layout->setContentsMargins(0, 0, 0, 0);
        preset_actions_layout->setSpacing(4);
        auto *new_preset = new QPushButton(preset_actions);
        new_preset->setIcon(fxm_icon("add.svg"));
        new_preset->setFixedSize(28, 24);
        new_preset->setToolTip(fxm_tr("OBSTitles.SaveGradientPreset"));
        preset_actions_layout->addWidget(new_preset);
        preset_actions_layout->addStretch(1);
        preset_layout->addWidget(preset_actions);

        auto *gradient_form = new QWidget(gradient_tab);
        auto *gradient_form_layout = new QGridLayout(gradient_form);
        gradient_form_layout->setContentsMargins(0, 0, 0, 0);
        gradient_form_layout->setHorizontalSpacing(6);
        gradient_form_layout->setVerticalSpacing(4);
        auto *name_edit = new QLineEdit(fxm_tr("OBSTitles.Custom"), gradient_form);
        name_edit->setStyleSheet(control_style);
        auto *type = new QComboBox(gradient_form);
        type->addItem(fxm_tr("OBSTitles.Linear"), 0);
        type->addItem(fxm_tr("OBSTitles.RadialGradient"), 1);
        type->addItem(fxm_tr("OBSTitles.ConicalGradient"), 2);
        type->setStyleSheet(control_style);
        preset_category->setStyleSheet(control_style);
        auto *repeat_mode = new QComboBox(gradient_form);
        repeat_mode->addItem(fxm_tr("OBSTitles.No"), 0);
        repeat_mode->addItem(fxm_tr("OBSTitles.Repeat"), 2);
        repeat_mode->addItem(fxm_tr("OBSTitles.Reflect"), 1);
        repeat_mode->setStyleSheet(control_style);
        // Compact square-layout controls: keep only the essentials visible.
        name_edit->hide();
        gradient_form_layout->addWidget(new QLabel(fxm_tr("OBSTitles.Type"), gradient_form), 0, 0);
        gradient_form_layout->addWidget(type, 0, 1);
        gradient_form_layout->addWidget(new QLabel(fxm_tr("OBSTitles.SpreadLabel"), gradient_form), 1, 0);
        gradient_form_layout->addWidget(repeat_mode, 1, 1);
        gradient_form_layout->setColumnStretch(1, 1);

        auto *preview = new GradientEditorPreview(gradient_tab);
        preview->setFixedHeight(80);

        auto *type_group = new QButtonGroup(gradient_tab);
        type_group->setExclusive(true);
        // Kept for existing signal wiring; gradient type is now chosen from the Photoshop-style Type combo.

        auto *start_color = new QPushButton(gradient_tab);
        auto *end_color = new QPushButton(gradient_tab);
        auto make_spin = [&](double lo, double hi, double step, int decimals = 2) {
            auto *spin = new QDoubleSpinBox(gradient_tab);
            spin->setRange(lo, hi);
            spin->setSingleStep(step);
            spin->setDecimals(decimals);
            spin->setButtonSymbols(QAbstractSpinBox::UpDownArrows);
            spin->setStyleSheet(control_style);
            return spin;
        };
        auto *start_pos = make_spin(0.0, 1.0, 0.01);
        auto *end_pos = make_spin(0.0, 1.0, 0.01);
        auto *start_opacity = make_spin(0.0, 1.0, 0.01);
        auto *end_opacity = make_spin(0.0, 1.0, 0.01);
        auto *gradient_opacity = make_spin(0.0, 1.0, 0.01);
        auto *angle = make_spin(-360.0, 360.0, 1.0, 0);
        angle->setSuffix(QStringLiteral("°"));
        auto *center_x = make_spin(-100.0, 100.0, 0.01);
        auto *center_y = make_spin(-100.0, 100.0, 0.01);
        auto *scale = make_spin(0.01, 100.0, 0.05);
        auto *focal_x = make_spin(-100.0, 100.0, 0.01);
        auto *focal_y = make_spin(-100.0, 100.0, 0.01);
        auto *reverse_gradient = new FxmSwitch(fxm_tr("OBSTitles.ReverseGradient"), gradient_tab);
        auto *dither_gradient = new FxmSwitch(fxm_tr("OBSTitles.Dither"), gradient_tab);
        for (auto *w : {gradient_opacity, center_x, center_y, scale, focal_x, focal_y})
            w->hide();
        gradient_form_layout->addWidget(new QLabel(fxm_tr("OBSTitles.Angle"), gradient_form), 0, 2);
        gradient_form_layout->addWidget(angle, 0, 3);
        auto *reverse_stops = new QPushButton(fxm_tr("OBSTitles.ReverseOrder"), gradient_form);
        gradient_form_layout->addWidget(reverse_stops, 1, 2, 1, 2);
        connect(reverse_stops, &QPushButton::clicked, &popup, [preview]() { preview->reverse(); });
        reverse_gradient->hide();
        dither_gradient->hide();

        if (stroke) {
            RichTextFill fill;
            if (inline_text_stroke) {
                fill = initial_inline_stroke.fill;
            } else {
                fill.type = layer_->stroke_fill_type == 2 ? 1 : 0;
                fill.color = eval_stroke_color(*layer_, local_time());
                fill.gradient_type = layer_->stroke_gradient_type;
                fill.gradient_spread = layer_->stroke_gradient_spread;
                fill.gradient_start_color = layer_->stroke_gradient_start_color;
                fill.gradient_end_color = layer_->stroke_gradient_end_color;
                fill.gradient_start_pos = layer_->stroke_gradient_start_pos;
                fill.gradient_end_pos = layer_->stroke_gradient_end_pos;
                fill.gradient_start_opacity = layer_->stroke_gradient_start_opacity;
                fill.gradient_end_opacity = layer_->stroke_gradient_end_opacity;
                fill.gradient_opacity = layer_->stroke_gradient_opacity;
                fill.gradient_angle = layer_->stroke_gradient_angle;
                fill.gradient_center_x = layer_->stroke_gradient_center_x;
                fill.gradient_center_y = layer_->stroke_gradient_center_y;
                fill.gradient_scale = layer_->stroke_gradient_scale;
                fill.gradient_focal_x = layer_->stroke_gradient_focal_x;
                fill.gradient_focal_y = layer_->stroke_gradient_focal_y;
            }
            type->setCurrentIndex(std::max(0, type->findData(fill.gradient_type)));
            repeat_mode->setCurrentIndex(std::max(0, repeat_mode->findData(fill.gradient_spread)));
            style_color_button(start_color, fill.gradient_start_color);
            style_color_button(end_color, fill.gradient_end_color);
            start_pos->setValue(fill.gradient_start_pos);
            end_pos->setValue(fill.gradient_end_pos);
            start_opacity->setValue(fill.gradient_start_opacity);
            end_opacity->setValue(fill.gradient_end_opacity);
            gradient_opacity->setValue(fill.gradient_opacity);
            angle->setValue(fill.gradient_angle);
            center_x->setValue(fill.gradient_center_x);
            center_y->setValue(fill.gradient_center_y);
            scale->setValue(fill.gradient_scale);
            focal_x->setValue(fill.gradient_focal_x);
            focal_y->setValue(fill.gradient_focal_y);
        } else {
            const RichTextFill fill = inline_text_fill ? initial_inline_fill
                                                       : RichTextFill();
            const int gradient_type = inline_text_fill ? fill.gradient_type : layer_->gradient_type;
            const int gradient_spread = inline_text_fill ? fill.gradient_spread : layer_->gradient_spread;
            const uint32_t start_argb = inline_text_fill ? fill.gradient_start_color : layer_->gradient_start_color;
            const uint32_t end_argb = inline_text_fill ? fill.gradient_end_color : layer_->gradient_end_color;
            type->setCurrentIndex(std::max(0, type->findData(gradient_type)));
            repeat_mode->setCurrentIndex(std::max(0, repeat_mode->findData(gradient_spread)));
            style_color_button(start_color, start_argb);
            style_color_button(end_color, end_argb);
            start_pos->setValue(inline_text_fill ? fill.gradient_start_pos : layer_->gradient_start_pos);
            end_pos->setValue(inline_text_fill ? fill.gradient_end_pos : layer_->gradient_end_pos);
            start_opacity->setValue(inline_text_fill ? fill.gradient_start_opacity : layer_->gradient_start_opacity);
            end_opacity->setValue(inline_text_fill ? fill.gradient_end_opacity : layer_->gradient_end_opacity);
            gradient_opacity->setValue(inline_text_fill ? fill.gradient_opacity : layer_->gradient_opacity);
            angle->setValue(inline_text_fill ? fill.gradient_angle : layer_->gradient_angle);
            center_x->setValue(inline_text_fill ? fill.gradient_center_x : layer_->gradient_center_x);
            center_y->setValue(inline_text_fill ? fill.gradient_center_y : layer_->gradient_center_y);
            scale->setValue(inline_text_fill ? fill.gradient_scale : layer_->gradient_scale);
            focal_x->setValue(inline_text_fill ? fill.gradient_focal_x : layer_->gradient_focal_x);
            focal_y->setValue(inline_text_fill ? fill.gradient_focal_y : layer_->gradient_focal_y);
        }
        start_color->setText(QString());
        end_color->setText(QString());

        auto *stops_box = new QGroupBox(fxm_tr("OBSTitles.Stops"), gradient_tab);
        stops_box->setStyleSheet(preset_box->styleSheet());
        auto *stops_layout = new QVBoxLayout(stops_box);
        stops_layout->setContentsMargins(5, 5, 5, 5);
        stops_layout->setSpacing(3);
        auto make_stop_row = [&](int stop_index, QPushButton *color_button, QDoubleSpinBox *pos_spin,
                                 QDoubleSpinBox *opacity_spin) {
            auto *row = new QWidget(stops_box);
            auto *layout = new QHBoxLayout(row);
            layout->setContentsMargins(0, 0, 0, 0);
            layout->setSpacing(6);
            color_button->setFixedSize(28, 18);
            layout->addWidget(new QLabel(stop_index < 2 ? (stop_index == 0 ? fxm_tr("OBSTitles.Start") : fxm_tr("OBSTitles.End"))
                                                        : fxm_tr("OBSTitles.Stop"), row));
            layout->addWidget(color_button);
            pos_spin->setSuffix(QStringLiteral("%"));
            pos_spin->setRange(0.0, 100.0);
            pos_spin->setDecimals(0);
            pos_spin->setFixedWidth(58);
            opacity_spin->setSuffix(QStringLiteral("%"));
            opacity_spin->setRange(0.0, 100.0);
            opacity_spin->setDecimals(0);
            opacity_spin->setFixedWidth(58);
            auto *delete_button = new QPushButton(row);
            delete_button->setIcon(fxm_icon("x.svg"));
            delete_button->setStyleSheet(QStringLiteral("padding:0;"));
            delete_button->setFixedSize(22, 22);
            delete_button->setEnabled(false);
            delete_button->setToolTip(fxm_tr("OBSTitles.StopDeleteLockedTooltip"));
            layout->addWidget(new QLabel(fxm_tr("OBSTitles.Location"), row));
            layout->addWidget(pos_spin);
            layout->addWidget(new QLabel(fxm_tr("OBSTitles.Opacity"), row));
            layout->addWidget(opacity_spin);
            layout->addWidget(delete_button);
            row->setProperty("stop_index", stop_index);
            stops_layout->addWidget(row);
            return row;
        };
        auto *stop0_row = make_stop_row(0, start_color, start_pos, start_opacity);
        auto *stop1_row = make_stop_row(1, end_color, end_pos, end_opacity);
        // Start/end controls remain as hidden backing controls for existing layer serialization.
        stop0_row->hide();
        stop1_row->hide();
        start_pos->setValue(start_pos->value() * 100.0);
        end_pos->setValue(end_pos->value() * 100.0);
        start_opacity->setValue(start_opacity->value() * 100.0);
        end_opacity->setValue(end_opacity->value() * 100.0);
