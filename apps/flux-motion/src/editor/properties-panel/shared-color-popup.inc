
/* Solid page of the Appearance colour selector, offered to other inspectors so
 * every colour in the editor is edited with the same window. */
bool fxm_edit_color_popup(QWidget *anchor, const QString &title, const QColor &initial,
                          std::function<void(const QColor &)> changed,
                          FxmPaintModeSwitch *mode_switch)
{
    const QPalette pal = qApp->palette();
    const QColor panel = pal.color(QPalette::Window);
    const QColor button = pal.color(QPalette::Button);
    const QColor border = pal.color(QPalette::Mid);
    const QColor highlight = pal.color(QPalette::Highlight);
    const QColor hover = button.lightness() < 128 ? button.lighter(122) : button.darker(108);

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

    const QColor start = initial.isValid() ? initial : QColor(Qt::white);
    auto *picker = new fxm::ui::ColorPicker(&popup, 170);
    picker->setFixedWidth(320);
    picker->set_color(start);
    picker->set_original(start);
    root->addWidget(picker);

    QColor selected = start;
    bool edited = false;
    auto apply = [&](const QColor &color, bool update_picker) {
        if (!color.isValid())
            return;
        selected = color;
        edited = true;
        if (update_picker)
            picker->set_color(color);
        if (changed)
            changed(color);
    };
    picker->changed = [&apply](const QColor &color) { apply(color, false); };

    auto make_chip = [&](ResponsiveSwatchGrid *grid, const QString &name, const QColor &color) {
        auto *chip = new fxm::ui::PaintSwatchButton(grid);
        chip->setFixedSize(20, 20);
        chip->setCursor(Qt::PointingHandCursor);
        chip->setProperty("fxmPreserveButtonMetrics", true);
        fxm::ui::set_swatch_brush(chip, QBrush(color));
        chip->setToolTip(fxm_color_swatch_tooltip(name, color, color.name(QColor::HexRgb).toUpper()));
        chip->setAutoDefault(false);
        QObject::connect(chip, &QPushButton::clicked, &popup,
                         [&apply, color]() { apply(color, true); });
        grid->addSwatch(chip);
    };

    QStringList recent = fxm_load_recent_color_hexes();
    root->addWidget(new QLabel(fxm_tr("OBSTitles.RecentColors"), &popup));
    auto *recent_grid = new ResponsiveSwatchGrid(&popup, 20, 4);
    recent_grid->setFixedSize(320, 44);
    for (int i = 0; i < recent.size() && i < 16; ++i) {
        QColor color;
        if (properties_parse_color_hex(recent[i], color))
            make_chip(recent_grid, fxm_tr("OBSTitles.RecentColors"), color);
    }
    root->addWidget(recent_grid);

    const std::vector<PropertiesColorLibrary> libraries = properties_load_color_libraries();
    auto *library_combo = new QComboBox(&popup);
    library_combo->setFixedHeight(24);
    fxm_apply_transform_panel_widget_style(library_combo);
    for (const PropertiesColorLibrary &library : libraries)
        library_combo->addItem(library.name);
    root->addWidget(library_combo);
    auto *scroll = new QScrollArea(&popup);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setFixedSize(320, 92);
    auto *library_grid = new ResponsiveSwatchGrid(scroll, 20, 4);
    scroll->setWidget(library_grid);
    root->addWidget(scroll);
    auto show_library = [&](int index) {
        library_grid->clearSwatches();
        if (index < 0 || index >= static_cast<int>(libraries.size()))
            return;
        for (const auto &entry : libraries[static_cast<size_t>(index)].colors)
            make_chip(library_grid, entry.name, entry.color);
    };
    QObject::connect(library_combo, QOverload<int>::of(&QComboBox::currentIndexChanged),
                     &popup, show_library);
    show_library(library_combo->currentIndex());

    /* Escape cancels; clicking elsewhere or closing keeps the colour. */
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

    if (cancelled)
        return false;
    if (edited && selected.alpha() > 0) {
        const QString hex = QStringLiteral("#") + fxm::ui::color_picker_hex(selected);
        for (int i = static_cast<int>(recent.size()) - 1; i >= 0; --i)
            if (recent[i].compare(hex, Qt::CaseInsensitive) == 0)
                recent.removeAt(i);
        recent.prepend(hex);
        while (recent.size() > 16)
            recent.removeLast();
        fxm_save_recent_color_hexes(recent);
    }
    return true;
}

bool fxm_edit_none_popup(QWidget *anchor, FxmPaintModeSwitch *mode_switch)
{
    const QPalette pal = qApp->palette();
    const QColor button = pal.color(QPalette::Button);
    const QColor hover = button.lightness() < 128 ? button.lighter(122) : button.darker(108);
    QDialog popup(anchor, Qt::Popup | Qt::FramelessWindowHint);
    QString css = QStringLiteral(
        "QDialog{background:@panel@;border:1px solid @border@;}"
        "QToolButton#FxmSegment{color:@text@;background:@button@;border:1px solid @border@;border-radius:2px;padding:4px 10px;}"
        "QToolButton#FxmSegment:hover{background:@hover@;}"
        "QToolButton#FxmSegment:checked{background:@highlight@;color:@highlightedText@;border-color:@highlight@;}"
        "QLabel{color:@text@;font-size:11px;background:transparent;}");
    css.replace(QStringLiteral("@panel@"), pal.color(QPalette::Window).name(QColor::HexRgb));
    css.replace(QStringLiteral("@border@"), pal.color(QPalette::Mid).name(QColor::HexRgb));
    css.replace(QStringLiteral("@text@"), pal.color(QPalette::WindowText).name(QColor::HexRgb));
    css.replace(QStringLiteral("@button@"), button.name(QColor::HexRgb));
    css.replace(QStringLiteral("@hover@"), hover.name(QColor::HexRgb));
    css.replace(QStringLiteral("@highlight@"), pal.color(QPalette::Highlight).name(QColor::HexRgb));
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
    auto *note = new QLabel(fxm_tr("OBSTitles.NoColor"), &popup);
    note->setAlignment(Qt::AlignCenter);
    note->setFixedSize(320, 72);
    root->addWidget(note);
    popup.adjustSize();
    QPoint desired = QCursor::pos() + QPoint(14, -popup.height() / 2);
    if (anchor)
        desired = anchor->mapToGlobal(QPoint(-popup.width() - 12, -popup.height() / 3));
    if (mode_switch && mode_switch->use_position)
        desired = mode_switch->position;
    popup.move(clamp_popup_position_to_screen(desired, popup.size(), anchor));
    popup.exec();
    return true;
}
