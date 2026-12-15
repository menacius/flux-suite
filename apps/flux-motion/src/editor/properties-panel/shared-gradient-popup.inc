
/* Gradient page of the Appearance selector, offered to other inspectors: the
 * same ramp, stop colour picker and preset library, working on a plain fill. */
bool fxm_edit_gradient_popup(QWidget *anchor, const QString &title,
                             const RichTextFill &initial,
                             std::function<void(const RichTextFill &)> changed,
                             FxmPaintModeSwitch *mode_switch)
{
    /* The GPU background shader carries this many stops between start and end. */
    constexpr int kMaxExtraStops = 8;

    const QPalette pal = qApp->palette();
    const QColor panel = pal.color(QPalette::Window);
    const QColor button = pal.color(QPalette::Button);
    const QColor border = pal.color(QPalette::Mid);
    const QColor highlight = pal.color(QPalette::Highlight);
    const QColor hover = button.lightness() < 128 ? button.lighter(122) : button.darker(108);
    const QString control_style = fxm_transform_panel_control_style(pal);

    QDialog popup(anchor, Qt::Popup | Qt::FramelessWindowHint);
    QString css = QStringLiteral(
        "QDialog{background:@panel@;border:1px solid @border@;}"
        "QToolButton#FxmSegment{color:@text@;background:@button@;border:1px solid @border@;border-radius:2px;padding:4px 10px;}"
        "QToolButton#FxmSegment:hover{background:@hover@;}"
        "QToolButton#FxmSegment:checked{background:@highlight@;color:@highlightedText@;border-color:@highlight@;}"
        "QLabel{color:@text@;font-size:11px;background:transparent;}"
        "QPushButton{color:@buttonText@;background:@button@;border:1px solid @border@;border-radius:2px;padding:3px 8px;font-size:11px;}"
        "QPushButton:hover{background:@hover@;}"
        "QLineEdit,QSpinBox{color:@controlText@;background:@controlBg@;border:1px solid @border@;border-radius:2px;padding:2px 4px;selection-background-color:@highlight@;}"
        "QLineEdit:focus,QSpinBox:focus{border-color:@highlight@;}");
    css.replace(QStringLiteral("@panel@"), panel.name(QColor::HexRgb));
    css.replace(QStringLiteral("@border@"), border.name(QColor::HexRgb));
    css.replace(QStringLiteral("@text@"), pal.color(QPalette::WindowText).name(QColor::HexRgb));
    css.replace(QStringLiteral("@buttonText@"), pal.color(QPalette::ButtonText).name(QColor::HexRgb));
    css.replace(QStringLiteral("@button@"), button.name(QColor::HexRgb));
    css.replace(QStringLiteral("@hover@"), hover.name(QColor::HexRgb));
    css.replace(QStringLiteral("@controlText@"), pal.color(QPalette::Text).name(QColor::HexRgb));
    css.replace(QStringLiteral("@controlBg@"), pal.color(QPalette::Base).name(QColor::HexRgb));
    css.replace(QStringLiteral("@highlight@"), highlight.name(QColor::HexRgb));
    css.replace(QStringLiteral("@highlightedText@"), pal.color(QPalette::HighlightedText).name(QColor::HexRgb));
    popup.setStyleSheet(css);

    auto *root = new QVBoxLayout(&popup);
    root->setContentsMargins(8, 8, 8, 8);
    root->setSpacing(6);
    root->setSizeConstraint(QLayout::SetFixedSize);

    if (mode_switch) {
        root->addWidget(fxm::ui::make_segmented(&popup, mode_switch->labels, mode_switch->current,
            [&popup, mode_switch](int id) {
                if (id == mode_switch->current)
                    return;
                mode_switch->requested = id;
                mode_switch->position = popup.pos();
                popup.accept();
            }));
    }



    auto *body = new QWidget(&popup);
    body->setFixedWidth(320);
    auto *layout = new QVBoxLayout(body);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);
    root->addWidget(body);

    auto *form = new QWidget(body);
    auto *grid = new QGridLayout(form);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(6);
    grid->setVerticalSpacing(4);
    auto *type = new QComboBox(form);
    type->addItem(fxm_tr("OBSTitles.Linear"), 0);
    type->addItem(fxm_tr("OBSTitles.Radial"), 1);
    type->addItem(fxm_tr("OBSTitles.Conical"), 2);
    type->setStyleSheet(control_style);
    auto *spread = new QComboBox(form);
    spread->addItem(fxm_tr("OBSTitles.No"), 0);
    spread->addItem(fxm_tr("OBSTitles.Repeat"), 2);
    spread->addItem(fxm_tr("OBSTitles.Reflect"), 1);
    spread->setStyleSheet(control_style);
    auto *angle = new QDoubleSpinBox(form);
    angle->setRange(-1000000.0, 1000000.0);
    angle->setDecimals(2);
    angle->setSuffix(QStringLiteral("°"));
    angle->setStyleSheet(control_style);
    auto *reverse = new QPushButton(fxm_tr("OBSTitles.ReverseOrder"), form);
    reverse->setAutoDefault(false);
    grid->addWidget(new QLabel(fxm_tr("OBSTitles.Type"), form), 0, 0);
    grid->addWidget(type, 0, 1);
    grid->addWidget(new QLabel(fxm_tr("OBSTitles.Angle"), form), 0, 2);
    grid->addWidget(angle, 0, 3);
    fxm_attach_angle_dial(angle);
    grid->addWidget(new QLabel(fxm_tr("OBSTitles.SpreadLabel"), form), 1, 0);
    grid->addWidget(spread, 1, 1);
    grid->addWidget(reverse, 1, 2, 1, 2);
    grid->setColumnStretch(1, 1);
    fxm_apply_transform_panel_widget_style(form);
    layout->addWidget(form);

    auto *preview = new GradientEditorPreview(body);
    preview->setFixedHeight(80);
    layout->addWidget(preview);

    auto *stops_box = new QGroupBox(fxm_tr("OBSTitles.Stops"), body);
    auto *stops_layout = new QVBoxLayout(stops_box);
    stops_layout->setContentsMargins(5, 5, 5, 5);
    stops_layout->setSpacing(3);
    auto *stop_row = new QWidget(stops_box);
    auto *stop_layout = new QHBoxLayout(stop_row);
    stop_layout->setContentsMargins(0, 0, 0, 0);
    stop_layout->setSpacing(4);
    auto *location = new QDoubleSpinBox(stop_row);
    location->setRange(0.0, 100.0);
    location->setDecimals(0);
    location->setSuffix(QStringLiteral("%"));
    location->setStyleSheet(control_style);
    location->setFixedWidth(64);
    auto *duplicate = new QPushButton(fxm_tr("OBSTitles.Duplicate"), stop_row);
    duplicate->setToolTip(fxm_tr("OBSTitles.DuplicateStopTooltip"));
    duplicate->setAutoDefault(false);
    auto *remove = new QPushButton(fxm_tr("OBSTitles.Delete"), stop_row);
    remove->setToolTip(fxm_tr("OBSTitles.DeleteStopTooltip"));
    remove->setAutoDefault(false);
    stop_layout->addWidget(new QLabel(fxm_tr("OBSTitles.Location"), stop_row));
    stop_layout->addWidget(location);
    stop_layout->addStretch(1);
    stop_layout->addWidget(duplicate);
    stop_layout->addWidget(remove);
    stops_layout->addWidget(stop_row);
    auto *picker = new fxm::ui::ColorPicker(stops_box, 110);
    stops_layout->addWidget(picker);

    auto *preset_box = new QGroupBox(fxm_tr("OBSTitles.Presets"), body);
    auto *preset_layout = new QVBoxLayout(preset_box);
    preset_layout->setContentsMargins(6, 6, 6, 6);
    preset_layout->setSpacing(4);
    auto *category = new QComboBox(preset_box);
    category->setAccessibleName(fxm_tr("OBSTitles.Category"));
    category->setStyleSheet(control_style);
    fxm_apply_transform_panel_widget_style(category);
    preset_layout->addWidget(category);
    auto *scroll = new QScrollArea(preset_box);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setFixedHeight(3 * 28 + 2 * 4);
    auto *strip = new ResponsiveSwatchGrid(preset_box, 28, 4);
    scroll->setWidget(strip);
    preset_layout->addWidget(scroll);
    auto *save = new QPushButton(preset_box);
    save->setIcon(fxm_icon("add.svg"));
    save->setFixedSize(28, 24);
    save->setToolTip(fxm_tr("OBSTitles.SaveGradientPreset"));
    save->setAutoDefault(false);
    preset_layout->addWidget(save, 0, Qt::AlignLeft);

    stops_box->setProperty("fxmPanelDefaultsDisabled", true);
    preset_box->setProperty("fxmPanelDefaultsDisabled", true);
    fxm_add_panel_section(layout, stops_box);
    fxm_add_panel_section(layout, preset_box);

    RichTextFill fill = initial;
    fill.type = 1;
    bool syncing = false;

    /* The ramp keeps colour and opacity apart; fold any colour alpha into the
     * stop opacity before handing the fill to it. */
    auto fold_alpha = [](uint32_t &argb, float &opacity) {
        opacity *= static_cast<float>((argb >> 24) & 0xFF) / 255.0f;
        argb |= 0xFF000000u;
    };
    fold_alpha(fill.gradient_start_color, fill.gradient_start_opacity);
    fold_alpha(fill.gradient_end_color, fill.gradient_end_opacity);
    for (GradientStop &stop : fill.gradient_stops)
        fold_alpha(stop.color, stop.opacity);

    auto sync_selection = [&]() {
        const int selected = preview->selected_stop();
        const bool valid = selected >= 0 && selected < preview->stop_count();
        QScopedValueRollback<bool> guard(syncing, true);
        location->setEnabled(valid);
        duplicate->setEnabled(valid && preview->stop_count() < 2 + kMaxExtraStops);
        remove->setEnabled(valid && selected >= 2);
        picker->setEnabled(valid);
        location->setValue(valid ? preview->stop_position(selected) * 100.0 : 0.0);
        preview->setToolTip(fxm_tr("OBSTitles.GradientStopsHint").arg(preview->stop_count()));
        if (valid) {
            QColor color = color_from_argb(preview->stop_color_argb(selected));
            color.setAlphaF(preview->stop_opacity(selected));
            picker->set_color(color);
            picker->set_original(color);
        }
    };
    auto show_fill = [&]() {
        QScopedValueRollback<bool> guard(syncing, true);
        type->setCurrentIndex(std::max(0, type->findData(fill.gradient_type)));
        spread->setCurrentIndex(std::max(0, spread->findData(fill.gradient_spread)));
        angle->setValue(fill.gradient_angle);
        preview->set_gradient(fill.gradient_type, fill.gradient_start_color,
                              fill.gradient_end_color, fill.gradient_start_pos,
                              fill.gradient_end_pos, fill.gradient_start_opacity,
                              fill.gradient_end_opacity, fill.gradient_opacity,
                              fill.gradient_angle, fill.gradient_center_x,
                              fill.gradient_center_y, fill.gradient_scale);
        preview->set_extra_stops(fill.gradient_stops);
    };
    auto publish = [&]() {
        fill.gradient_type = type->currentData().toInt();
        fill.gradient_spread = spread->currentData().toInt();
        fill.gradient_angle = static_cast<float>(angle->value());
        fill.gradient_start_color = preview->stop_color_argb(0);
        fill.gradient_end_color = preview->stop_color_argb(1);
        fill.gradient_start_pos = static_cast<float>(preview->stop_position(0));
        fill.gradient_end_pos = static_cast<float>(preview->stop_position(1));
        fill.gradient_start_opacity = static_cast<float>(preview->stop_opacity(0));
        fill.gradient_end_opacity = static_cast<float>(preview->stop_opacity(1));
        fill.gradient_stops = preview->extra_stops();
        if (changed)
            changed(fill);
    };

    preview->selection_changed = [&](int) { sync_selection(); };
    preview->gradient_changed = [&]() {
        if (syncing)
            return;
        if (preview->stop_count() > 2 + kMaxExtraStops) {
            preview->remove_stop(preview->selected_stop());
            return;
        }
        publish();
        QScopedValueRollback<bool> guard(syncing, true);
        const int selected = preview->selected_stop();
        if (selected >= 0)
            location->setValue(preview->stop_position(selected) * 100.0);
    };
    picker->changed = [&](const QColor &color) {
        const int selected = preview->selected_stop();
        if (!syncing && selected >= 0)
            preview->set_stop_color(selected, color);
    };
    QObject::connect(type, QOverload<int>::of(&QComboBox::currentIndexChanged), &popup, [&](int) {
        if (!syncing)
            preview->set_gradient_type(type->currentData().toInt());
    });
    QObject::connect(spread, QOverload<int>::of(&QComboBox::currentIndexChanged), &popup, [&](int) {
        if (!syncing)
            publish();
    });
    QObject::connect(angle, QOverload<double>::of(&QDoubleSpinBox::valueChanged), &popup, [&](double value) {
        if (!syncing)
            preview->set_angle(value);
    });
    QObject::connect(reverse, &QPushButton::clicked, &popup, [&]() { preview->reverse(); });
    QObject::connect(location, QOverload<double>::of(&QDoubleSpinBox::valueChanged), &popup, [&](double value) {
        const int selected = preview->selected_stop();
        if (!syncing && selected >= 0)
            preview->set_stop_position(selected, value / 100.0);
    });
    QObject::connect(duplicate, &QPushButton::clicked, &popup, [&]() {
        const int source = preview->selected_stop();
        if (source < 0)
            return;
        QColor color = color_from_argb(preview->stop_color_argb(source));
        color.setAlphaF(preview->stop_opacity(source));
        preview->add_stop(std::clamp(preview->stop_position(source) + 0.08, 0.0, 1.0), color);
    });
    QObject::connect(remove, &QPushButton::clicked, &popup, [&]() {
        if (preview->selected_stop() >= 2)
            preview->remove_stop(preview->selected_stop());
    });

    auto library = std::make_shared<obsfxm::StylePresetLibrary>();
    std::function<void()> refresh_presets = [&]() {
        library->load();
        QString wanted = QSettings(QStringLiteral("FluxMotion"), QStringLiteral("Color"))
            .value(QStringLiteral("gradientPresetCategory")).toString();
        {
            const QSignalBlocker blocker(category);
            category->clear();
            category->addItem(fxm_tr("OBSTitles.AllCategories"), QString());
            for (const QString &name : library->categories(obsfxm::StylePresetKind::Gradient))
                category->addItem(name, name);
            const int found = category->findData(wanted);
            category->setCurrentIndex(std::max(0, found));
            if (found < 0)
                wanted.clear();
        }
        strip->clearSwatches();
        for (const auto &preset : library->presets(obsfxm::StylePresetKind::Gradient)) {
            if (!wanted.isEmpty() && preset.category != wanted)
                continue;
            auto *swatch = new QToolButton(strip);
            swatch->setObjectName(QStringLiteral("FluxMotionGradientPresetSwatch"));
            swatch->setFixedSize(28, 28);
            swatch->setIcon(QIcon(obsfxm::StylePresetLibrary::thumbnail(preset, QSize(24, 24))));
            swatch->setIconSize(QSize(24, 24));
            swatch->setToolTip(obsfxm::StylePresetLibrary::gradientDescription(preset));
            swatch->setStyleSheet(QStringLiteral(
                "QToolButton{padding:1px;border:1px solid %1;border-radius:4px;background:%2;}"
                "QToolButton:hover{border:1px solid %3;}")
                .arg(border.name(QColor::HexRgb), pal.color(QPalette::Base).name(QColor::HexRgb),
                     pal.color(QPalette::WindowText).name(QColor::HexRgb)));
            QObject::connect(swatch, &QToolButton::clicked, &popup, [&, preset]() {
                RichTextFill next = fill;
                std::vector<GradientStop> stops;
                if (!obsfxm::StylePresetLibrary::gradientPresetToFill(preset, next, &stops))
                    return;
                if (static_cast<int>(stops.size()) > kMaxExtraStops)
                    stops.resize(kMaxExtraStops);
                next.gradient_stops = std::move(stops);
                fold_alpha(next.gradient_start_color, next.gradient_start_opacity);
                fold_alpha(next.gradient_end_color, next.gradient_end_opacity);
                for (GradientStop &stop : next.gradient_stops)
                    fold_alpha(stop.color, stop.opacity);
                fill = next;
                show_fill();
                preview->set_selected_stop(0);
                publish();
            });
            strip->addSwatch(swatch);
        }
    };
    QObject::connect(category, QOverload<int>::of(&QComboBox::activated), &popup, [&](int) {
        QSettings(QStringLiteral("FluxMotion"), QStringLiteral("Color")).setValue(
            QStringLiteral("gradientPresetCategory"), category->currentData().toString());
        refresh_presets();
    });
    QObject::connect(save, &QPushButton::clicked, &popup, [&]() {
        bool ok = false;
        const QString name = QInputDialog::getText(
            &popup, fxm_tr("OBSTitles.SaveGradientPreset"),
            fxm_tr("OBSTitles.StylePresetName"), QLineEdit::Normal, QString(), &ok).trimmed();
        if (!ok || name.isEmpty())
            return;
        QString target = QInputDialog::getText(
            &popup, fxm_tr("OBSTitles.Category"),
            fxm_tr("OBSTitles.Category"), QLineEdit::Normal,
            QStringLiteral("User"), &ok).trimmed();
        if (!ok)
            return;
        if (target.isEmpty())
            target = QStringLiteral("User");
        QSettings(QStringLiteral("FluxMotion"), QStringLiteral("Color")).setValue(
            QStringLiteral("gradientPresetCategory"), target);
        library->upsert(obsfxm::StylePresetLibrary::makeGradientPreset(
            fill, fill.gradient_stops, name, target));
        refresh_presets();
    });

    show_fill();
    refresh_presets();
    preview->set_selected_stop(0);

    /* Escape cancels; clicking elsewhere or closing keeps the gradient. */
    bool cancelled = false;
    auto *escape = new QShortcut(QKeySequence(Qt::Key_Escape), &popup);
    QObject::connect(escape, &QShortcut::activated, &popup, [&]() {
        cancelled = true;
        popup.reject();
    });

    popup.adjustSize();
    QPoint desired = QCursor::pos() + QPoint(14, -popup.height() / 2);
    if (anchor)
        desired = anchor->mapToGlobal(QPoint(-popup.width() - 12, -popup.height() / 3));
    if (mode_switch && mode_switch->use_position)
        desired = mode_switch->position;
    popup.move(clamp_popup_position_to_screen(desired, popup.size(), anchor));
    popup.exec();
    return !cancelled;
}
