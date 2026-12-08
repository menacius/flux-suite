#include "layout-properties-widget.h"
#include "title-localization.h"
#include "title-assets.h"

#include "fxm-inspector-widgets.h"
#include "fxm-modern-controls.h"
#include "layout-engine.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFrame>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>

namespace {

constexpr double kMaxExtent = 16384.0;

QString edge_name(LayoutEdge edge)
{
    switch (edge) {
    case LayoutEdge::Left: return fxm_tr("OBSTitles.Left");
    case LayoutEdge::Right: return fxm_tr("OBSTitles.Right");
    case LayoutEdge::Top: return fxm_tr("OBSTitles.PropertiesTabsTop");
    case LayoutEdge::Bottom: return fxm_tr("OBSTitles.PropertiesTabsBottom");
    case LayoutEdge::CenterX: return fxm_tr("OBSTitles.CenterX");
    case LayoutEdge::CenterY: return fxm_tr("OBSTitles.CenterY");
    }
    return QString();
}

LayoutEdge matching_axis_edge(LayoutEdge requested, LayoutEdge reference)
{
    if (layout_edge_is_horizontal(requested) == layout_edge_is_horizontal(reference))
        return requested;
    switch (requested) {
    case LayoutEdge::Left: return LayoutEdge::Top;
    case LayoutEdge::Right: return LayoutEdge::Bottom;
    case LayoutEdge::CenterX: return LayoutEdge::CenterY;
    case LayoutEdge::Top: return LayoutEdge::Left;
    case LayoutEdge::Bottom: return LayoutEdge::Right;
    case LayoutEdge::CenterY: return LayoutEdge::CenterX;
    }
    return reference;
}

const Layer *find_layer_ptr(const Title &title, const std::string &id)
{
    for (const auto &layer : title.layers)
        if (layer && layer->id == id)
            return layer.get();
    return nullptr;
}

void clear_layout(QLayout *layout)
{
    while (QLayoutItem *item = layout->takeAt(0)) {
        if (QWidget *widget = item->widget()) {
            widget->hide();
            widget->deleteLater();
        }
        delete item;
    }
}

} // namespace

LayoutPropertiesWidget::LayoutPropertiesWidget(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("FxmLayoutProperties"));
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(10, 6, 10, 10);
    root->setSpacing(8);

    lbl_status_ = new QLabel(this);
    lbl_status_->setWordWrap(true);
    const QColor tint = palette().color(QPalette::Highlight);
    lbl_status_->setStyleSheet(QStringLiteral(
        "color:%1;background:rgba(%2,%3,%4,48);border:1px solid rgba(%2,%3,%4,120);"
        "border-radius:6px;padding:5px 7px;font-size:11px;")
        .arg(palette().color(QPalette::WindowText).name())
        .arg(tint.red()).arg(tint.green()).arg(tint.blue()));
    root->addWidget(lbl_status_);

    /* Every visual layer gets the same three sections in the same order.
     * Settings that cannot apply to the selection are disabled and explained
     * instead of disappearing. */
    build_container_section(root);
    build_item_section(root);
    build_pins_section(root);
    root->addStretch(1);
}

QDoubleSpinBox *LayoutPropertiesWidget::make_spin(double minimum, double maximum,
                                                  double step, int decimals)
{
    auto *spin = new QDoubleSpinBox(this);
    spin->setRange(minimum, maximum);
    spin->setSingleStep(step);
    spin->setDecimals(decimals);
    spin->setKeyboardTracking(false);
    spin->setAccelerated(true);
    spin->setMinimumWidth(40);
    return spin;
}

QComboBox *LayoutPropertiesWidget::make_combo(const QStringList &items)
{
    auto *combo = new QComboBox(this);
    combo->addItems(items);
    combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    combo->setMinimumContentsLength(4);
    return combo;
}

FxmSegmentedControl *LayoutPropertiesWidget::make_choice(
    const QList<LayoutChoice> &options, std::function<void(int)> apply)
{
    auto *control = new FxmSegmentedControl(this);
    for (const LayoutChoice &option : options)
        control->addOption(option.text && *option.text ? fxm_tr(option.text) : QString(), option.icon,
                           option.tooltip && *option.tooltip ? fxm_tr(option.tooltip) : QString());
    connect(control, &FxmSegmentedControl::selected, this,
            [this, apply](int index) {
                if (loading_ || !layer_)
                    return;
                apply(index);
                commit();
            });
    return control;
}

LayoutPropertiesWidget::InsetsEditor
LayoutPropertiesWidget::make_insets_editor(std::function<LayoutInsets *()> target)
{
    InsetsEditor editor;
    editor.row = new QWidget(this);
    auto *grid = new QGridLayout(editor.row);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(4);
    grid->setVerticalSpacing(4);

    editor.link = fxm_make_tool_button("sides-unlinked.svg", QString(),
                                       fxm_tr("OBSTitles.UseOneValueForAllFourSides"),
                                       editor.row);
    editor.link->setCheckable(true);
    QToolButton *link = editor.link;
    connect(link, &QToolButton::toggled, link, [link](bool on) {
        link->setIcon(fxm_icon(on ? "sides-linked.svg" : "sides-unlinked.svg"));
    });

    QDoubleSpinBox **spin_targets[] = {&editor.left, &editor.top, &editor.right, &editor.bottom};
    for (int i = 0; i < 4; ++i)
        *spin_targets[i] = make_spin(-kMaxExtent, kMaxExtent, 1.0);
    const std::array<QDoubleSpinBox *, 4> spins = {editor.left, editor.top, editor.right,
                                                   editor.bottom};
    struct Side { const char *letter; const char *name; int row; int column; };
    const Side sides[] = {{"L", "OBSTitles.Left", 0, 0}, {"T", "OBSTitles.PropertiesTabsTop", 1, 0},
                          {"R", "OBSTitles.Right", 0, 2}, {"B", "OBSTitles.PropertiesTabsBottom", 1, 2}};
    for (int i = 0; i < 4; ++i) {
        QDoubleSpinBox *spin = spins[i];
        spin->setButtonSymbols(QAbstractSpinBox::NoButtons);
        spin->setToolTip(fxm_tr(sides[i].name));
        auto *caption = make_drag_label(QString::fromLatin1(sides[i].letter), spin, editor.row);
        caption->setToolTip(fxm_tr(sides[i].name));
        caption->setFixedWidth(10);
        grid->addWidget(caption, sides[i].row, sides[i].column);
        grid->addWidget(spin, sides[i].row, sides[i].column + 1);
        connect(spin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
                [this, target, i, spins, link](double value) {
                    if (loading_ || !layer_)
                        return;
                    LayoutInsets *insets = target();
                    if (!insets)
                        return;
                    double *fields[] = {&insets->left, &insets->top, &insets->right,
                                        &insets->bottom};
                    if (link->isChecked()) {
                        for (int side = 0; side < 4; ++side) {
                            *fields[side] = value;
                            const QSignalBlocker blocker(spins[side]);
                            spins[side]->setValue(value);
                        }
                    } else {
                        *fields[i] = value;
                    }
                    commit();
                });
    }
    grid->addWidget(editor.link, 0, 4, 2, 1, Qt::AlignVCenter);
    grid->setColumnStretch(1, 1);
    grid->setColumnStretch(3, 1);
    return editor;
}

void LayoutPropertiesWidget::load_insets(const InsetsEditor &editor,
                                         const LayoutInsets &insets,
                                         bool layer_changed)
{
    editor.left->setValue(insets.left);
    editor.top->setValue(insets.top);
    editor.right->setValue(insets.right);
    editor.bottom->setValue(insets.bottom);
    const bool uniform = insets.left == insets.top && insets.left == insets.right &&
                         insets.left == insets.bottom;
    /* A newly selected layer starts linked when its sides agree; afterwards
     * the user's choice stays. */
    if (!uniform)
        editor.link->setChecked(false);
    else if (layer_changed)
        editor.link->setChecked(true);
}

QLabel *LayoutPropertiesWidget::make_drag_label(const QString &text, QWidget *field,
                                                QWidget *parent)
{
    auto *label = new NumericDragLabel(
        text, field, parent, [this]() { emit value_drag_changed(true); },
        [this]() { emit value_drag_changed(false); });
    label->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    label->setStyleSheet(QStringLiteral("font-size:11px;background:transparent;"));
    return label;
}

void LayoutPropertiesWidget::add_row(QFormLayout *form, const QString &text,
                                     QWidget *field)
{
    QWidget *host = form->parentWidget();
    QLabel *label = qobject_cast<QAbstractSpinBox *>(field)
        ? make_drag_label(text, field, host) : new QLabel(text, host);
    label->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    label->setStyleSheet(QStringLiteral("font-size:11px;background:transparent;"));
    label->setMinimumWidth(78);
    label->setMinimumHeight(24);
    form->addRow(label, field);
}

void LayoutPropertiesWidget::set_row_visible(QFormLayout *form, QWidget *field,
                                             bool visible)
{
    if (!form || !field)
        return;
    field->setVisible(visible);
    if (QWidget *label = form->labelForField(field))
        label->setVisible(visible);
}

void LayoutPropertiesWidget::set_row_enabled(QFormLayout *form, QWidget *field,
                                             bool enabled)
{
    if (!form || !field)
        return;
    field->setEnabled(enabled);
    if (QWidget *label = form->labelForField(field))
        label->setEnabled(enabled);
}

void LayoutPropertiesWidget::commit()
{
    if (loading_ || !layer_)
        return;
    emit layout_changed();
}

/* ── Container ─────────────────────────────────────────────────────── */

void LayoutPropertiesWidget::build_container_section(QVBoxLayout *root)
{
    container_section_ = new FxmSubsection(fxm_tr("OBSTitles.ArrangeChildren"),
                                           QStringLiteral("layout.container"), this);
    QVBoxLayout *body = container_section_->body();

    cmb_mode_ = new FxmSegmentedControl(container_section_);
    cmb_mode_->addOption(fxm_tr("OBSTitles.Free"), nullptr,
                         fxm_tr("OBSTitles.ChildrenKeepTheirOwnPositions"));
    cmb_mode_->addOption(fxm_tr("OBSTitles.Stack"), nullptr,
                         fxm_tr("OBSTitles.ChildrenLineUpInARowOr"));
    cmb_mode_->addOption(fxm_tr("OBSTitles.ChartTable"), nullptr,
                         fxm_tr("OBSTitles.ChildrenFillAGridOfCellsThat"));
    body->addWidget(cmb_mode_);
    connect(cmb_mode_, &FxmSegmentedControl::selected, this, [this](int index) {
        if (loading_ || !layer_ || layer_->type != LayerType::Group)
            return;
        LayoutContainer &c = layer_->layout.container;
        c.mode = static_cast<LayoutContainerMode>(std::clamp(index, 0, 2));
        if (c.mode == LayoutContainerMode::Table && c.columns.empty()) {
            c.columns = {LayoutTrack {}, LayoutTrack {}};
            c.rows = {LayoutTrack {}, LayoutTrack {}};
            c.padding = {0.0, 0.0, 0.0, 0.0};
        }
        if (c.mode == LayoutContainerMode::Table && title_) {
            /* Spread existing children over the grid instead of stacking them
             * all in the first cell. */
            int next = 0;
            const int columns = c.column_count();
            for (auto it = title_->layers.rbegin(); it != title_->layers.rend(); ++it) {
                const auto &child = *it;
                if (!child || child->parent_id != layer_->id ||
                    child->layout.item.role != LayoutItemRole::Flow)
                    continue;
                child->layout.item.row = next / columns;
                child->layout.item.column = next % columns;
                ++next;
            }
            while (static_cast<int>(c.rows.size()) * columns < next)
                c.rows.push_back(LayoutTrack {});
        }
        commit();
        refresh();
    });

    lbl_container_hint_ = fxm_make_inspector_hint(QString(), container_section_);
    body->addWidget(lbl_container_hint_);

    container_settings_ = new QWidget(container_section_);
    container_form_ = fxm_make_inspector_form(container_settings_);
    body->addWidget(container_settings_);

    /* Stack */
    cmb_direction_ = make_choice(
        {{"", "layout-direction-horizontal.svg", "OBSTitles.RowLeftToRight"},
         {"", "layout-direction-vertical.svg", "OBSTitles.ColumnTopToBottom"}},
        [this](int index) {
            layer_->layout.container.direction = static_cast<LayoutDirection>(index);
            refresh_axis_icons();
        });
    add_row(container_form_, fxm_tr("OBSTitles.Direction"), cmb_direction_);

    cmb_justify_ = make_choice(
        {{"", "align-left.svg", "OBSTitles.PackAtTheStart"},
         {"", "align-horizontal-center.svg", "OBSTitles.PackInTheCenter"},
         {"", "align-right.svg", "OBSTitles.PackAtTheEnd"},
         {"", "distribute-horizontal.svg", "OBSTitles.SpaceBetween"}},
        [this](int index) {
            layer_->layout.container.justify = static_cast<LayoutJustify>(index);
        });
    add_row(container_form_, fxm_tr("OBSTitles.Distribute"), cmb_justify_);

    cmb_align_ = make_choice(
        {{"", "align-top.svg", "OBSTitles.AlignToTheStart"},
         {"", "align-vertical-center.svg", "OBSTitles.AlignToTheMiddle"},
         {"", "align-bottom.svg", "OBSTitles.AlignToTheEnd"},
         {"", "stretch-vertical.svg", "OBSTitles.Stretch"}},
        [this](int index) {
            layer_->layout.container.align = static_cast<LayoutAlign>(index);
        });
    add_row(container_form_, fxm_tr("OBSTitles.Align"), cmb_align_);

    auto bind_double = [this](QDoubleSpinBox *spin, double LayoutContainer::*field) {
        connect(spin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
                [this, field](double value) {
                    if (loading_ || !layer_) return;
                    layer_->layout.container.*field = value;
                    commit();
                });
    };
    auto make_pixels = [this](double minimum) {
        auto *spin = make_spin(minimum, kMaxExtent, 1.0);
        spin->setSuffix(QStringLiteral(" px"));
        return spin;
    };

    spn_gap_ = make_pixels(-kMaxExtent);
    add_row(container_form_, fxm_tr("OBSTitles.Gap"), spn_gap_);
    bind_double(spn_gap_, &LayoutContainer::gap);

    /* Table */
    spn_columns_ = new QSpinBox(this);
    spn_columns_->setRange(1, 64);
    spn_columns_->setKeyboardTracking(false);
    spn_rows_ = new QSpinBox(this);
    spn_rows_->setRange(1, 256);
    spn_rows_->setKeyboardTracking(false);
    add_row(container_form_, fxm_tr("OBSTitles.Columns"), spn_columns_);
    add_row(container_form_, fxm_tr("OBSTitles.Rows"), spn_rows_);
    auto resize_tracks = [this](bool columns, int count) {
        if (loading_ || !layer_) return;
        auto &tracks = columns ? layer_->layout.container.columns
                               : layer_->layout.container.rows;
        if (tracks.empty())
            tracks.push_back(LayoutTrack {});
        tracks.resize(static_cast<std::size_t>(std::max(1, count)),
                      tracks.empty() ? LayoutTrack {} : tracks.back());
        rebuild_tracks(columns);
        commit();
    };
    connect(spn_columns_, QOverload<int>::of(&QSpinBox::valueChanged), this,
            [resize_tracks](int value) { resize_tracks(true, value); });
    connect(spn_rows_, QOverload<int>::of(&QSpinBox::valueChanged), this,
            [resize_tracks](int value) { resize_tracks(false, value); });

    spn_column_gap_ = make_pixels(0.0);
    spn_row_gap_ = make_pixels(0.0);
    add_row(container_form_, fxm_tr("OBSTitles.ColumnGap"), spn_column_gap_);
    add_row(container_form_, fxm_tr("OBSTitles.RowGap"), spn_row_gap_);
    bind_double(spn_column_gap_, &LayoutContainer::column_gap);
    bind_double(spn_row_gap_, &LayoutContainer::row_gap);

    cmb_cell_align_h_ = make_choice(
        {{"", "align-left.svg", "OBSTitles.Left"}, {"", "align-horizontal-center.svg", "OBSTitles.Center"},
         {"", "align-right.svg", "OBSTitles.Right"}, {"", "stretch-horizontal.svg", "OBSTitles.Stretch"}},
        [this](int index) {
            layer_->layout.container.cell_align_h = static_cast<LayoutAlign>(index);
        });
    cmb_cell_align_v_ = make_choice(
        {{"", "align-top.svg", "OBSTitles.PropertiesTabsTop"}, {"", "align-vertical-center.svg", "OBSTitles.Middle"},
         {"", "align-bottom.svg", "OBSTitles.PropertiesTabsBottom"}, {"", "stretch-vertical.svg", "OBSTitles.Stretch"}},
        [this](int index) {
            layer_->layout.container.cell_align_v = static_cast<LayoutAlign>(index);
        });
    add_row(container_form_, fxm_tr("OBSTitles.CellAlignH"), cmb_cell_align_h_);
    add_row(container_form_, fxm_tr("OBSTitles.CellAlignV"), cmb_cell_align_v_);

    cell_padding_ = make_insets_editor([this]() -> LayoutInsets * {
        return layer_ ? &layer_->layout.container.cell_padding : nullptr;
    });
    add_row(container_form_, fxm_tr("OBSTitles.CellPadding"), cell_padding_.row);

    /* Frame (Stack + Table) */
    padding_ = make_insets_editor([this]() -> LayoutInsets * {
        return layer_ ? &layer_->layout.container.padding : nullptr;
    });
    add_row(container_form_, fxm_tr("OBSTitles.Padding"), padding_.row);

    const QList<LayoutChoice> frame_sizing = {
        {"OBSTitles.Hug", nullptr, "OBSTitles.FollowTheSizeOfTheContent"},
        {"OBSTitles.Fixed", nullptr, "OBSTitles.KeepTheGroupSOwnSize"}};
    cmb_width_sizing_ = make_choice(frame_sizing, [this](int index) {
        layer_->layout.container.width_sizing = static_cast<LayoutContainerSizing>(index);
    });
    cmb_height_sizing_ = make_choice(frame_sizing, [this](int index) {
        layer_->layout.container.height_sizing = static_cast<LayoutContainerSizing>(index);
    });
    add_row(container_form_, fxm_tr("OBSTitles.Width"), cmb_width_sizing_);
    add_row(container_form_, fxm_tr("OBSTitles.Height"), cmb_height_sizing_);

    spn_min_width_ = make_pixels(0.0);
    spn_min_height_ = make_pixels(0.0);
    add_row(container_form_, fxm_tr("OBSTitles.MinWidth"), spn_min_width_);
    add_row(container_form_, fxm_tr("OBSTitles.MinHeight"), spn_min_height_);
    bind_double(spn_min_width_, &LayoutContainer::min_width);
    bind_double(spn_min_height_, &LayoutContainer::min_height);

    /* Table structure */
    table_extras_ = new QWidget(container_section_);
    auto *extras = new QVBoxLayout(table_extras_);
    extras->setContentsMargins(0, 0, 0, 0);
    extras->setSpacing(6);
    auto *sizes = new FxmSubsection(fxm_tr("OBSTitles.ColumnAndRowSizes"),
                                    QStringLiteral("layout.tracks"), table_extras_, false);
    column_tracks_ = new QWidget(sizes);
    column_tracks_layout_ = new QVBoxLayout(column_tracks_);
    column_tracks_layout_->setContentsMargins(0, 0, 0, 0);
    column_tracks_layout_->setSpacing(6);
    row_tracks_ = new QWidget(sizes);
    row_tracks_layout_ = new QVBoxLayout(row_tracks_);
    row_tracks_layout_->setContentsMargins(0, 0, 0, 0);
    row_tracks_layout_->setSpacing(6);
    sizes->body()->addWidget(column_tracks_);
    sizes->body()->addWidget(row_tracks_);
    extras->addWidget(sizes);

    auto *actions_host = new QWidget(table_extras_);
    auto *actions = new FxmFlowLayout(actions_host, 4, 4);
    auto add_action = [this, actions, actions_host](const char *icon, const QString &text,
                                                    const QString &tip, const QString &action) {
        QToolButton *button = fxm_make_tool_button(icon, text, tip, actions_host);
        actions->addWidget(button);
        connect(button, &QToolButton::clicked, this, [this, action]() {
            if (layer_)
                emit structure_action_requested(action, layer_->id);
        });
    };
    add_action("add.svg", QStringLiteral("Row"), fxm_tr("OBSTitles.AppendARowOfTextCells"),
               QStringLiteral("table-add-row"));
    add_action("add.svg", QStringLiteral("Column"), fxm_tr("OBSTitles.AppendAColumnOfTextCells"),
               QStringLiteral("table-add-column"));
    add_action("text.svg", fxm_tr("OBSTitles.FillEmptyCells"),
               fxm_tr("OBSTitles.CreateATextLayerInEveryEmpty"),
               QStringLiteral("table-fill-text"));
    add_action("shape-rectangle.svg", fxm_tr("OBSTitles.CellBackgrounds"),
               fxm_tr("OBSTitles.CreateARectangleBehindEveryCellStyle"),
               QStringLiteral("table-cell-backgrounds"));
    add_action("table.svg", fxm_tr("OBSTitles.RowStripes"),
               fxm_tr("OBSTitles.CreateARectangleBehindEverySecondRow"),
               QStringLiteral("table-row-backgrounds"));
    extras->addWidget(actions_host);
    body->addWidget(table_extras_);

    root->addWidget(container_section_);
}

void LayoutPropertiesWidget::rebuild_tracks(bool columns)
{
    QVBoxLayout *list = columns ? column_tracks_layout_ : row_tracks_layout_;
    QWidget *host = columns ? column_tracks_ : row_tracks_;
    clear_layout(list);
    if (!layer_)
        return;
    auto &tracks = columns ? layer_->layout.container.columns
                           : layer_->layout.container.rows;
    if (tracks.empty())
        tracks.push_back(LayoutTrack {});

    const QString name = columns ? fxm_tr("OBSTitles.Column") : fxm_tr("OBSTitles.Row");
    for (int i = 0; i < static_cast<int>(tracks.size()); ++i) {
        auto *entry = new QWidget(host);
        auto *grid = new QGridLayout(entry);
        grid->setContentsMargins(0, 0, 0, 0);
        grid->setHorizontalSpacing(4);
        grid->setVerticalSpacing(3);
        auto *label = new QLabel(name.arg(i + 1), entry);
        label->setMinimumWidth(62);
        auto *mode = new QComboBox(entry);
        mode->addItems({fxm_tr("OBSTitles.Auto"), fxm_tr("OBSTitles.Fixed"), fxm_tr("OBSTitles.Fill")});
        mode->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        mode->setMinimumContentsLength(4);
        mode->setToolTip(QStringLiteral(
            "Auto fits the widest content. Fixed uses the value in pixels. "
            "Fill shares the remaining space by weight (needs a Fixed table size)."));
        auto make_track_spin = [entry](const QString &prefix, const QString &tip, int decimals) {
            auto *spin = new QDoubleSpinBox(entry);
            spin->setRange(0.0, kMaxExtent);
            spin->setDecimals(decimals);
            spin->setPrefix(prefix);
            spin->setToolTip(tip);
            spin->setKeyboardTracking(false);
            spin->setMinimumWidth(40);
            return spin;
        };
        auto *value = make_track_spin(QString(), fxm_tr("OBSTitles.SizeOrWeight"), 1);
        auto *minimum = make_track_spin(QStringLiteral("min "), fxm_tr("OBSTitles.MinimumSize"), 0);
        auto *maximum = make_track_spin(QStringLiteral("max "),
                                        QStringLiteral("Maximum size (0 = unlimited)"), 0);
        maximum->setSpecialValueText(fxm_tr("OBSTitles.Max"));

        const LayoutTrack &track = tracks[i];
        mode->setCurrentIndex(static_cast<int>(track.sizing));
        value->setValue(track.size);
        value->setEnabled(track.sizing != LayoutTrackSizing::Auto);
        value->setSuffix(track.sizing == LayoutTrackSizing::Fill ? QStringLiteral(" fr")
                                                                 : QStringLiteral(" px"));
        minimum->setValue(track.min_size);
        maximum->setValue(track.max_size);

        grid->addWidget(label, 0, 0);
        grid->addWidget(mode, 0, 1);
        grid->addWidget(value, 0, 2);
        grid->addWidget(minimum, 1, 1);
        grid->addWidget(maximum, 1, 2);
        grid->setColumnStretch(1, 1);
        grid->setColumnStretch(2, 1);
        fxm_apply_transform_panel_widget_style(entry);
        list->addWidget(entry);

        auto track_ref = [this, columns, i]() -> LayoutTrack * {
            if (!layer_) return nullptr;
            auto &entries = columns ? layer_->layout.container.columns
                                    : layer_->layout.container.rows;
            return i < static_cast<int>(entries.size()) ? &entries[i] : nullptr;
        };
        connect(mode, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                [this, track_ref, value](int index) {
                    if (loading_) return;
                    LayoutTrack *t = track_ref();
                    if (!t) return;
                    const auto sizing = static_cast<LayoutTrackSizing>(index);
                    if (sizing == LayoutTrackSizing::Fill && t->sizing != LayoutTrackSizing::Fill)
                        t->size = 1.0;
                    else if (sizing == LayoutTrackSizing::Fixed && t->sizing != LayoutTrackSizing::Fixed)
                        t->size = 120.0;
                    t->sizing = sizing;
                    {
                        QSignalBlocker blocker(value);
                        value->setValue(t->size);
                    }
                    value->setEnabled(sizing != LayoutTrackSizing::Auto);
                    value->setSuffix(sizing == LayoutTrackSizing::Fill ? QStringLiteral(" fr")
                                                                       : QStringLiteral(" px"));
                    commit();
                });
        connect(value, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
                [this, track_ref](double v) {
                    if (loading_) return;
                    if (LayoutTrack *t = track_ref()) { t->size = v; commit(); }
                });
        connect(minimum, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
                [this, track_ref](double v) {
                    if (loading_) return;
                    if (LayoutTrack *t = track_ref()) { t->min_size = v; commit(); }
                });
        connect(maximum, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
                [this, track_ref](double v) {
                    if (loading_) return;
                    if (LayoutTrack *t = track_ref()) { t->max_size = v; commit(); }
                });
    }
}

/* ── Item ──────────────────────────────────────────────────────────── */

void LayoutPropertiesWidget::build_item_section(QVBoxLayout *root)
{
    item_section_ = new FxmSubsection(fxm_tr("OBSTitles.PlacementInParent"),
                                      QStringLiteral("layout.item"), this);
    QVBoxLayout *body = item_section_->body();

    lbl_item_hint_ = fxm_make_inspector_hint(
        fxm_tr("OBSTitles.NotInsideAStackOrTableSo"),
        item_section_);
    body->addWidget(lbl_item_hint_);

    item_settings_ = new QWidget(item_section_);
    item_form_ = fxm_make_inspector_form(item_settings_);
    body->addWidget(item_settings_);

    cmb_role_ = make_combo({fxm_tr("OBSTitles.FlowItem"), fxm_tr("OBSTitles.BackgroundFillsContainer"),
                            fxm_tr("OBSTitles.CellBackground"), fxm_tr("OBSTitles.IgnoreLayout")});
    cmb_role_->setToolTip(QStringLiteral(
        "Background stretches to the whole container frame. Cell background "
        "fills its table cell including padding. Ignore layout keeps the "
        "layer free (pins still apply)."));
    add_row(item_form_, fxm_tr("OBSTitles.Role"), cmb_role_);
    connect(cmb_role_, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int index) {
                if (loading_ || !layer_) return;
                layer_->layout.item.role = static_cast<LayoutItemRole>(index);
                commit();
                refresh();
            });

    const QList<LayoutChoice> sizing = {
        {"OBSTitles.Hug", nullptr, "OBSTitles.FollowTheSizeOfTheContent"},
        {"OBSTitles.Fixed", nullptr, "OBSTitles.KeepTheLayerSOwnSize"},
        {"OBSTitles.Fill", nullptr, "OBSTitles.TakeTheSpaceTheContainerHasLeft"}};
    cmb_item_width_ = make_choice(sizing, [this](int index) {
        layer_->layout.item.width_sizing = static_cast<LayoutItemSizing>(index);
    });
    cmb_item_height_ = make_choice(sizing, [this](int index) {
        layer_->layout.item.height_sizing = static_cast<LayoutItemSizing>(index);
    });
    add_row(item_form_, fxm_tr("OBSTitles.Width"), cmb_item_width_);
    add_row(item_form_, fxm_tr("OBSTitles.Height"), cmb_item_height_);

    /* Option 0 inherits the container's alignment (stored as -1). */
    cmb_item_align_h_ = make_choice(
        {{"OBSTitles.Auto", nullptr, "OBSTitles.UseTheContainerSAlignment"},
         {"", "align-left.svg", "OBSTitles.Left"}, {"", "align-horizontal-center.svg", "OBSTitles.Center"},
         {"", "align-right.svg", "OBSTitles.Right"}, {"", "stretch-horizontal.svg", "OBSTitles.Stretch"}},
        [this](int index) {
            layer_->layout.item.align_h = static_cast<LayoutItemAlign>(index - 1);
        });
    cmb_item_align_v_ = make_choice(
        {{"OBSTitles.Auto", nullptr, "OBSTitles.UseTheContainerSAlignment"},
         {"", "align-top.svg", "OBSTitles.PropertiesTabsTop"}, {"", "align-vertical-center.svg", "OBSTitles.Middle"},
         {"", "align-bottom.svg", "OBSTitles.PropertiesTabsBottom"}, {"", "stretch-vertical.svg", "OBSTitles.Stretch"}},
        [this](int index) {
            layer_->layout.item.align_v = static_cast<LayoutItemAlign>(index - 1);
        });
    add_row(item_form_, fxm_tr("OBSTitles.AlignH"), cmb_item_align_h_);
    add_row(item_form_, fxm_tr("OBSTitles.AlignV"), cmb_item_align_v_);

    margin_ = make_insets_editor([this]() -> LayoutInsets * {
        return layer_ ? &layer_->layout.item.margin : nullptr;
    });
    add_row(item_form_, fxm_tr("OBSTitles.Margin"), margin_.row);

    cell_row_ = new QWidget(this);
    auto *cell_layout = new QGridLayout(cell_row_);
    cell_layout->setContentsMargins(0, 0, 0, 0);
    cell_layout->setHorizontalSpacing(4);
    cell_layout->setVerticalSpacing(4);
    auto make_int = [this](int minimum, int maximum, const QString &prefix,
                           const QString &tip) {
        auto *spin = new QSpinBox(cell_row_);
        spin->setRange(minimum, maximum);
        spin->setKeyboardTracking(false);
        spin->setPrefix(prefix);
        spin->setToolTip(tip);
        spin->setMinimumWidth(40);
        return spin;
    };
    spn_cell_row_ = make_int(1, 256, QStringLiteral("row "), fxm_tr("OBSTitles.TableRow"));
    spn_cell_column_ = make_int(1, 64, QStringLiteral("col "), fxm_tr("OBSTitles.TableColumn"));
    spn_row_span_ = make_int(1, 256, QStringLiteral("tall "), fxm_tr("OBSTitles.RowsCovered"));
    spn_column_span_ = make_int(1, 64, QStringLiteral("wide "), fxm_tr("OBSTitles.ColumnsCovered"));
    cell_layout->addWidget(spn_cell_row_, 0, 0);
    cell_layout->addWidget(spn_cell_column_, 0, 1);
    cell_layout->addWidget(spn_row_span_, 1, 0);
    cell_layout->addWidget(spn_column_span_, 1, 1);
    add_row(item_form_, fxm_tr("OBSTitles.Cell"), cell_row_);
    auto bind_cell = [this](QSpinBox *spin, int LayoutItem::*field, int offset) {
        connect(spin, QOverload<int>::of(&QSpinBox::valueChanged), this,
                [this, field, offset](int value) {
                    if (loading_ || !layer_) return;
                    layer_->layout.item.*field = value - offset;
                    commit();
                });
    };
    bind_cell(spn_cell_row_, &LayoutItem::row, 1);
    bind_cell(spn_cell_column_, &LayoutItem::column, 1);
    bind_cell(spn_row_span_, &LayoutItem::row_span, 0);
    bind_cell(spn_column_span_, &LayoutItem::column_span, 0);

    chk_collapse_ = new FxmSwitch(fxm_tr("OBSTitles.CollapseWhenEmpty"), item_section_);
    chk_collapse_->setToolTip(QStringLiteral(
        "An empty text leaves the flow together with its gap."));
    body->addWidget(chk_collapse_);
    connect(chk_collapse_, &QCheckBox::toggled, this, [this](bool on) {
        if (loading_ || !layer_) return;
        layer_->layout.item.collapse_when_empty = on;
        commit();
    });

    root->addWidget(item_section_);
}

/* ── Pins ──────────────────────────────────────────────────────────── */

void LayoutPropertiesWidget::build_pins_section(QVBoxLayout *root)
{
    pins_section_ = new FxmSubsection(fxm_tr("OBSTitles.Pins"), QStringLiteral("layout.pins"), this);

    btn_add_pin_ = fxm_make_tool_button(
        "add.svg", fxm_tr("OBSTitles.AddPin"),
        QStringLiteral("Attach this layer's edges to another layer or to the canvas. The "
                       "layer follows when the target changes size or position."),
        pins_section_);
    btn_add_pin_->setPopupMode(QToolButton::InstantPopup);
    auto *menu = new QMenu(btn_add_pin_);
    struct Preset { const char *text; int id; };
    const Preset presets[] = {
        {"OBSTitles.MatchTargetWidthLeftRight", 0},
        {"OBSTitles.MatchTargetHeightTopBottom", 1},
        {"OBSTitles.CoverTargetAllEdges", 2},
        {"OBSTitles.PlaceBelowTarget", 3},
        {"OBSTitles.PlaceRightOfTarget", 4},
        {"OBSTitles.CenterOnTarget", 5},
        {"OBSTitles.SingleEdge", 6},
    };
    for (const Preset &preset : presets) {
        if (preset.id == 6)
            menu->addSeparator();
        QAction *action = menu->addAction(fxm_tr(preset.text));
        const int id = preset.id;
        connect(action, &QAction::triggered, this, [this, id]() { add_pin_preset(id); });
    }
    btn_add_pin_->setMenu(menu);
    pins_section_->addHeaderWidget(btn_add_pin_);

    lbl_pins_hint_ = fxm_make_inspector_hint(QString(), pins_section_);
    pins_section_->body()->addWidget(lbl_pins_hint_);

    pins_list_host_ = new QWidget(pins_section_);
    pins_list_ = new QVBoxLayout(pins_list_host_);
    pins_list_->setContentsMargins(0, 0, 0, 0);
    pins_list_->setSpacing(6);
    pins_section_->body()->addWidget(pins_list_host_);

    root->addWidget(pins_section_);
}

void LayoutPropertiesWidget::add_pin_preset(int preset)
{
    if (!layer_ || !title_)
        return;
    /* Default target: the nearest sibling above this layer in the panel,
     * otherwise the parent frame / canvas. */
    std::string target;
    const auto &layers = title_->layers;
    auto self = std::find_if(layers.begin(), layers.end(),
                             [this](const auto &l) { return l.get() == layer_.get(); });
    if (self != layers.end()) {
        for (auto it = self + 1; it != layers.end(); ++it)
            if (*it && (*it)->parent_id == layer_->parent_id) { target = (*it)->id; break; }
        if (target.empty())
            for (auto it = std::make_reverse_iterator(self); it != layers.rend(); ++it)
                if (*it && (*it)->parent_id == layer_->parent_id) { target = (*it)->id; break; }
    }
    auto &pins = layer_->layout.pins;
    auto add = [&](LayoutEdge edge, LayoutEdge target_edge, double offset) {
        pins.erase(std::remove_if(pins.begin(), pins.end(),
                                  [edge](const LayoutPin &p) { return p.edge == edge; }),
                   pins.end());
        pins.push_back({true, edge, target, target_edge, offset});
    };
    switch (preset) {
    case 0: add(LayoutEdge::Left, LayoutEdge::Left, 0); add(LayoutEdge::Right, LayoutEdge::Right, 0); break;
    case 1: add(LayoutEdge::Top, LayoutEdge::Top, 0); add(LayoutEdge::Bottom, LayoutEdge::Bottom, 0); break;
    case 2:
        add(LayoutEdge::Left, LayoutEdge::Left, -16); add(LayoutEdge::Right, LayoutEdge::Right, 16);
        add(LayoutEdge::Top, LayoutEdge::Top, -8); add(LayoutEdge::Bottom, LayoutEdge::Bottom, 8);
        break;
    case 3: add(LayoutEdge::Top, LayoutEdge::Bottom, 8); add(LayoutEdge::Left, LayoutEdge::Left, 0); break;
    case 4: add(LayoutEdge::Left, LayoutEdge::Right, 16); add(LayoutEdge::CenterY, LayoutEdge::CenterY, 0); break;
    case 5: add(LayoutEdge::CenterX, LayoutEdge::CenterX, 0); add(LayoutEdge::CenterY, LayoutEdge::CenterY, 0); break;
    default: pins.push_back({true, LayoutEdge::Left, target, LayoutEdge::Left, 0.0}); break;
    }
    if (pins.size() > 12)
        pins.resize(12);
    pins_section_->setExpanded(true);
    commit();
    refresh();
}

void LayoutPropertiesWidget::rebuild_pins()
{
    clear_layout(pins_list_);
    if (!layer_ || !title_)
        return;

    /* Targets: the parent frame/canvas plus every sibling. */
    QStringList target_names;
    std::vector<std::string> target_ids;
    target_names << (layer_->parent_id.empty() ? QStringLiteral("Canvas")
                                               : fxm_tr("OBSTitles.ParentGroup"));
    target_ids.push_back(std::string());
    for (auto it = title_->layers.rbegin(); it != title_->layers.rend(); ++it) {
        const auto &candidate = *it;
        if (!candidate || candidate.get() == layer_.get() ||
            candidate->parent_id != layer_->parent_id ||
            candidate->type == LayerType::Audio || candidate->type == LayerType::Light)
            continue;
        target_names << QString::fromStdString(candidate->name);
        target_ids.push_back(candidate->id);
    }

    for (int index = 0; index < static_cast<int>(layer_->layout.pins.size()); ++index) {
        const LayoutPin &pin = layer_->layout.pins[index];
        auto *card = new QFrame(pins_list_host_);
        card->setObjectName(QStringLiteral("FxmPinCard"));
        card->setStyleSheet(QStringLiteral(
            "QFrame#FxmPinCard{border:1px solid %1;border-radius:6px;}"
            "QLabel{font-size:11px;background:transparent;}")
            .arg(palette().color(QPalette::Mid).name()));
        auto *grid = new QGridLayout(card);
        grid->setContentsMargins(6, 5, 6, 6);
        grid->setHorizontalSpacing(6);
        grid->setVerticalSpacing(4);

        auto *enabled = new FxmSwitch(fxm_tr("OBSTitles.Pin").arg(index + 1), card);
        enabled->setChecked(pin.enabled);
        enabled->setToolTip(fxm_tr("OBSTitles.EnableOrDisableThisPinTooltip"));
        enabled->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
        auto make_pin_combo = [card](const QString &tip) {
            auto *combo = new QComboBox(card);
            combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
            combo->setMinimumContentsLength(4);
            combo->setToolTip(tip);
            return combo;
        };
        auto *edge = make_pin_combo(fxm_tr("OBSTitles.EdgeOfThisLayer"));
        for (int e = 0; e <= 5; ++e)
            edge->addItem(edge_name(static_cast<LayoutEdge>(e)), e);
        edge->setCurrentIndex(static_cast<int>(pin.edge));
        auto *target = make_pin_combo(fxm_tr("OBSTitles.LayerToFollow"));
        target->addItems(target_names);
        int target_index = 0;
        for (int t = 0; t < static_cast<int>(target_ids.size()); ++t)
            if (target_ids[t] == pin.target_id) target_index = t;
        target->setCurrentIndex(target_index);
        auto *target_edge = make_pin_combo(fxm_tr("OBSTitles.EdgeOfTheTarget"));
        for (int e = 0; e <= 5; ++e) {
            const auto candidate = static_cast<LayoutEdge>(e);
            if (layout_edge_is_horizontal(candidate) == layout_edge_is_horizontal(pin.edge))
                target_edge->addItem(edge_name(candidate), e);
        }
        target_edge->setCurrentIndex(std::max(0, target_edge->findData(static_cast<int>(pin.target_edge))));
        auto *offset = new QDoubleSpinBox(card);
        offset->setRange(-kMaxExtent, kMaxExtent);
        offset->setDecimals(0);
        offset->setKeyboardTracking(false);
        offset->setValue(pin.offset);
        offset->setSuffix(QStringLiteral(" px"));
        offset->setMinimumWidth(40);
        auto *remove = fxm_make_tool_button("x.svg", QString(), fxm_tr("OBSTitles.RemovePin"), card);

        auto caption = [card](const QString &text) {
            auto *label = new QLabel(text, card);
            label->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
            label->setMinimumWidth(62);
            return label;
        };
        grid->addWidget(enabled, 0, 0, 1, 2, Qt::AlignLeft);
        grid->addWidget(remove, 0, 2, Qt::AlignRight);
        grid->addWidget(caption(fxm_tr("OBSTitles.ThisEdge")), 1, 0);
        grid->addWidget(edge, 1, 1, 1, 2);
        grid->addWidget(caption(fxm_tr("OBSTitles.Follows")), 2, 0);
        grid->addWidget(target, 2, 1, 1, 2);
        grid->addWidget(caption(fxm_tr("OBSTitles.ItsEdge")), 3, 0);
        grid->addWidget(target_edge, 3, 1, 1, 2);
        grid->addWidget(caption(fxm_tr("OBSTitles.Offset")), 4, 0);
        grid->addWidget(offset, 4, 1, 1, 2);
        grid->setColumnStretch(1, 1);
        fxm_apply_transform_panel_widget_style(card);
        pins_list_->addWidget(card);

        auto pin_ref = [this, index]() -> LayoutPin * {
            if (!layer_ || index >= static_cast<int>(layer_->layout.pins.size()))
                return nullptr;
            return &layer_->layout.pins[index];
        };
        auto refresh_later = [this]() {
            QMetaObject::invokeMethod(this, [this]() { refresh(); }, Qt::QueuedConnection);
        };
        connect(enabled, &QCheckBox::toggled, this, [this, pin_ref, refresh_later](bool on) {
            if (loading_) return;
            if (LayoutPin *p = pin_ref()) { p->enabled = on; commit(); refresh_later(); }
        });
        connect(edge, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                [this, pin_ref, refresh_later](int value) {
                    if (loading_) return;
                    LayoutPin *p = pin_ref();
                    if (!p) return;
                    p->edge = static_cast<LayoutEdge>(value);
                    p->target_edge = matching_axis_edge(p->target_edge, p->edge);
                    commit();
                    refresh_later();
                });
        connect(target, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                [this, pin_ref, target_ids](int value) {
                    if (loading_) return;
                    LayoutPin *p = pin_ref();
                    if (!p || value < 0 || value >= static_cast<int>(target_ids.size())) return;
                    p->target_id = target_ids[value];
                    commit();
                });
        connect(target_edge, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                [this, pin_ref, target_edge](int value) {
                    if (loading_) return;
                    LayoutPin *p = pin_ref();
                    if (!p || value < 0) return;
                    p->target_edge = static_cast<LayoutEdge>(target_edge->itemData(value).toInt());
                    commit();
                });
        connect(offset, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
                [this, pin_ref](double value) {
                    if (loading_) return;
                    if (LayoutPin *p = pin_ref()) { p->offset = value; commit(); }
                });
        connect(remove, &QToolButton::clicked, this, [this, index, refresh_later]() {
            if (loading_ || !layer_ || index >= static_cast<int>(layer_->layout.pins.size()))
                return;
            layer_->layout.pins.erase(layer_->layout.pins.begin() + index);
            commit();
            refresh_later();
        });
    }
}

/* ── Context / refresh ─────────────────────────────────────────────── */

void LayoutPropertiesWidget::set_context(std::shared_ptr<Title> title,
                                         std::shared_ptr<Layer> layer)
{
    const bool same = title_ == title && layer_ == layer;
    title_ = std::move(title);
    layer_ = std::move(layer);
    if (!same)
        layer_changed_ = true;
    if (!same || isVisible())
        refresh();
}

/* The cross axis of a row is vertical and that of a column horizontal, so the
 * alignment glyphs follow the stack direction. */
void LayoutPropertiesWidget::refresh_axis_icons()
{
    if (!layer_)
        return;
    const bool row = layer_->layout.container.direction == LayoutDirection::Horizontal;
    cmb_justify_->setOption(0, row ? "align-left.svg" : "align-top.svg",
                            fxm_tr("OBSTitles.PackAtTheStart"));
    cmb_justify_->setOption(1, row ? "align-horizontal-center.svg" : "align-vertical-center.svg",
                            fxm_tr("OBSTitles.PackInTheCenter"));
    cmb_justify_->setOption(2, row ? "align-right.svg" : "align-bottom.svg",
                            fxm_tr("OBSTitles.PackAtTheEnd"));
    cmb_justify_->setOption(3, row ? "distribute-horizontal.svg" : "distribute-vertical.svg",
                            fxm_tr("OBSTitles.SpaceBetween"));
    cmb_align_->setOption(0, row ? "align-top.svg" : "align-left.svg",
                          row ? fxm_tr("OBSTitles.AlignTops") : fxm_tr("OBSTitles.AlignLeftEdges"));
    cmb_align_->setOption(1, row ? "align-vertical-center.svg" : "align-horizontal-center.svg",
                          fxm_tr("OBSTitles.AlignCenters"));
    cmb_align_->setOption(2, row ? "align-bottom.svg" : "align-right.svg",
                          row ? fxm_tr("OBSTitles.AlignBottoms") : fxm_tr("OBSTitles.AlignRightEdges"));
    cmb_align_->setOption(3, row ? "stretch-vertical.svg" : "stretch-horizontal.svg",
                          row ? fxm_tr("OBSTitles.StretchToTheRowHeight")
                              : fxm_tr("OBSTitles.StretchToTheColumnWidth"));
}

void LayoutPropertiesWidget::refresh()
{
    const bool visual = layer_ && layer_->type != LayerType::Audio &&
                        layer_->type != LayerType::Light;
    const bool shown = visual && title_;
    container_section_->setVisible(shown);
    item_section_->setVisible(shown);
    pins_section_->setVisible(shown);
    if (!shown) {
        lbl_status_->setVisible(false);
        return;
    }
    const bool was_loading = loading_;
    loading_ = true;
    const bool layer_changed = layer_changed_;
    layer_changed_ = false;

    const Layer *parent = layer_->parent_id.empty()
        ? nullptr : find_layer_ptr(*title_, layer_->parent_id);
    const bool parent_is_container = parent && parent->type == LayerType::Group &&
                                     parent->layout.container.active();
    const bool parent_is_table = parent_is_container &&
        parent->layout.container.mode == LayoutContainerMode::Table;

    /* Arrange children */
    const bool is_group = layer_->type == LayerType::Group;
    const LayoutContainer &c = layer_->layout.container;
    const bool stack = is_group && c.mode == LayoutContainerMode::Stack;
    const bool table = is_group && c.mode == LayoutContainerMode::Table;
    cmb_mode_->setEnabled(is_group);
    cmb_mode_->setCurrentIndex(is_group ? static_cast<int>(c.mode) : 0);
    lbl_container_hint_->setText(!is_group
        ? QStringLiteral("Only groups can arrange other layers. Put this layer in a group "
                         "to stack it or lay it out in a table.")
        : QStringLiteral("Children keep their own positions. Choose Stack or Table to "
                         "arrange them automatically."));
    lbl_container_hint_->setVisible(!stack && !table);
    container_settings_->setVisible(stack || table);
    table_extras_->setVisible(table);
    if (stack || table) {
        cmb_direction_->setCurrentIndex(static_cast<int>(c.direction));
        refresh_axis_icons();
        spn_gap_->setValue(c.gap);
        cmb_justify_->setCurrentIndex(static_cast<int>(c.justify));
        cmb_align_->setCurrentIndex(static_cast<int>(c.align));
        load_insets(padding_, c.padding, layer_changed);
        cmb_width_sizing_->setCurrentIndex(static_cast<int>(c.width_sizing));
        cmb_height_sizing_->setCurrentIndex(static_cast<int>(c.height_sizing));
        spn_min_width_->setValue(c.min_width);
        spn_min_height_->setValue(c.min_height);
        spn_columns_->setValue(c.column_count());
        spn_rows_->setValue(c.row_count());
        spn_column_gap_->setValue(c.column_gap);
        spn_row_gap_->setValue(c.row_gap);
        load_insets(cell_padding_, c.cell_padding, layer_changed);
        cmb_cell_align_h_->setCurrentIndex(static_cast<int>(c.cell_align_h));
        cmb_cell_align_v_->setCurrentIndex(static_cast<int>(c.cell_align_v));
        for (QWidget *w : {static_cast<QWidget *>(cmb_direction_), static_cast<QWidget *>(spn_gap_),
                           static_cast<QWidget *>(cmb_justify_), static_cast<QWidget *>(cmb_align_)})
            set_row_visible(container_form_, w, stack);
        for (QWidget *w : {static_cast<QWidget *>(spn_columns_), static_cast<QWidget *>(spn_rows_),
                           static_cast<QWidget *>(spn_column_gap_), static_cast<QWidget *>(spn_row_gap_),
                           cell_padding_.row, static_cast<QWidget *>(cmb_cell_align_h_),
                           static_cast<QWidget *>(cmb_cell_align_v_)})
            set_row_visible(container_form_, w, table);
    }
    if (table) {
        rebuild_tracks(true);
        rebuild_tracks(false);
    }

    /* Placement in parent */
    const LayoutItem &item = layer_->layout.item;
    cmb_role_->setCurrentIndex(static_cast<int>(item.role));
    cmb_item_width_->setCurrentIndex(static_cast<int>(item.width_sizing));
    cmb_item_height_->setCurrentIndex(static_cast<int>(item.height_sizing));
    cmb_item_align_h_->setCurrentIndex(static_cast<int>(item.align_h) + 1);
    cmb_item_align_v_->setCurrentIndex(static_cast<int>(item.align_v) + 1);
    load_insets(margin_, item.margin, layer_changed);
    chk_collapse_->setChecked(item.collapse_when_empty);
    spn_cell_row_->setValue(item.row + 1);
    spn_cell_column_->setValue(item.column + 1);
    spn_row_span_->setValue(item.row_span);
    spn_column_span_->setValue(item.column_span);

    const bool flow = parent_is_container && item.role == LayoutItemRole::Flow;
    const bool in_cell = flow || item.role == LayoutItemRole::CellBackground;
    set_row_enabled(item_form_, cmb_role_, parent_is_container);
    set_row_enabled(item_form_, cmb_item_width_, flow);
    set_row_enabled(item_form_, cmb_item_height_, flow);
    set_row_enabled(item_form_, cmb_item_align_h_, flow);
    set_row_enabled(item_form_, cmb_item_align_v_, flow);
    set_row_enabled(item_form_, margin_.row,
                    parent_is_container && item.role != LayoutItemRole::Absolute);
    set_row_visible(item_form_, cell_row_, parent_is_table);
    set_row_enabled(item_form_, cell_row_, in_cell);
    chk_collapse_->setEnabled(flow && fxm::layout::layout_layer_is_text_like(*layer_));
    lbl_item_hint_->setVisible(!parent_is_container);

    /* Pins */
    const bool in_flow = parent_is_container &&
        item.role != LayoutItemRole::Absolute && !layer_->layout.has_enabled_pins();
    const int pin_count = static_cast<int>(layer_->layout.pins.size());
    pins_section_->setTitle(pin_count ? fxm_tr("OBSTitles.Pins2").arg(pin_count)
                                      : QStringLiteral("Pins"));
    lbl_pins_hint_->setText(in_flow
        ? fxm_tr("OBSTitles.ThePlacesThisLayerAddingAPin")
              .arg(parent_is_table ? QStringLiteral("table") : QStringLiteral("stack"))
        : QStringLiteral("Pin an edge so this layer follows another layer or the canvas, "
                         "for example a background that always covers a title."));
    lbl_pins_hint_->setVisible(in_flow || pin_count == 0);
    btn_add_pin_->setEnabled(pin_count < 12);
    pins_list_host_->setVisible(pin_count > 0);
    rebuild_pins();

    /* Status: explain what currently drives this layer. */
    QStringList status;
    if (in_flow) {
        status << fxm_tr("OBSTitles.PositionIsSetByPositionKeyframesMove")
                      .arg(parent_is_table ? QStringLiteral("table") : QStringLiteral("stack"),
                           QString::fromStdString(parent->name));
    }
    if (layer_->layout.has_enabled_pins())
        status << fxm_tr("OBSTitles.PinnedPositionFollowsItsPinTargets");
    if ((stack || table) &&
        (c.width_sizing == LayoutContainerSizing::Hug ||
         c.height_sizing == LayoutContainerSizing::Hug))
        status << fxm_tr("OBSTitles.SizeHugsTheContent");
    if (status.isEmpty())
        status << fxm_tr("OBSTitles.FreePositionSetItInTransform");
    lbl_status_->setText(status.join(QLatin1Char(' ')));
    lbl_status_->setVisible(true);

    loading_ = was_loading;
}
