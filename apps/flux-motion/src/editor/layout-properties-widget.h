#pragma once

#include "title-data.h"

#include <QList>
#include <QWidget>

#include <functional>
#include <memory>
#include <string>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QLabel;
class QSpinBox;
class QToolButton;
class QVBoxLayout;
class FxmSegmentedControl;
class FxmSubsection;

/* Inspector for responsive layout. Every visual layer shows the same three
 * sections:
 *   - Arrange children: Free / Stack / Table container settings (Groups only);
 *   - Placement in parent: role, Hug/Fixed/Fill, alignment, margins and table
 *     cell, effective inside a Stack or Table;
 *   - Pins.
 * Settings that cannot apply to the selection are disabled and explained.
 *
 * The widget edits the selected Layer directly and reports every edit with
 * layout_changed(); the editor then re-solves and re-renders the title. */
class LayoutPropertiesWidget : public QWidget {
    Q_OBJECT

public:
    explicit LayoutPropertiesWidget(QWidget *parent = nullptr);

    void set_context(std::shared_ptr<Title> title, std::shared_ptr<Layer> layer);
    void refresh();

signals:
    void layout_changed();
    /* A numeric label is being dragged; the editor groups the edits. */
    void value_drag_changed(bool active);
    /* Structural edits (creating layers) run in the editor so the layer list,
     * selection and undo stay coherent. Actions: "table-cell-backgrounds",
     * "table-row-backgrounds", "table-fill-text", "table-add-row",
     * "table-add-column". */
    void structure_action_requested(const QString &action,
                                    const std::string &layer_id);

private:
    struct InsetsEditor {
        QWidget *row = nullptr;
        QDoubleSpinBox *left = nullptr;
        QDoubleSpinBox *top = nullptr;
        QDoubleSpinBox *right = nullptr;
        QDoubleSpinBox *bottom = nullptr;
        QToolButton *link = nullptr;
    };
    struct LayoutChoice {
        const char *text;
        const char *icon;
        const char *tooltip;
    };

    QDoubleSpinBox *make_spin(double minimum, double maximum, double step,
                              int decimals = 0);
    QComboBox *make_combo(const QStringList &items);
    FxmSegmentedControl *make_choice(const QList<LayoutChoice> &options,
                                     std::function<void(int)> apply);
    InsetsEditor make_insets_editor(std::function<LayoutInsets *()> target);
    void load_insets(const InsetsEditor &editor, const LayoutInsets &insets,
                     bool layer_changed);
    QLabel *make_drag_label(const QString &text, QWidget *field, QWidget *parent);
    void add_row(QFormLayout *form, const QString &text, QWidget *field);
    void set_row_visible(QFormLayout *form, QWidget *field, bool visible);
    void set_row_enabled(QFormLayout *form, QWidget *field, bool enabled);

    void build_container_section(QVBoxLayout *root);
    void build_item_section(QVBoxLayout *root);
    void build_pins_section(QVBoxLayout *root);

    void refresh_axis_icons();
    void rebuild_tracks(bool columns);
    void rebuild_pins();
    void add_pin_preset(int preset);
    void commit();

    std::shared_ptr<Title> title_;
    std::shared_ptr<Layer> layer_;
    bool loading_ = false;
    bool layer_changed_ = true;

    QLabel *lbl_status_ = nullptr;

    /* Arrange children */
    FxmSubsection *container_section_ = nullptr;
    QLabel *lbl_container_hint_ = nullptr;
    QWidget *container_settings_ = nullptr;
    QFormLayout *container_form_ = nullptr;
    FxmSegmentedControl *cmb_mode_ = nullptr;
    FxmSegmentedControl *cmb_direction_ = nullptr;
    QDoubleSpinBox *spn_gap_ = nullptr;
    FxmSegmentedControl *cmb_justify_ = nullptr;
    FxmSegmentedControl *cmb_align_ = nullptr;
    InsetsEditor padding_;
    FxmSegmentedControl *cmb_width_sizing_ = nullptr;
    FxmSegmentedControl *cmb_height_sizing_ = nullptr;
    QDoubleSpinBox *spn_min_width_ = nullptr;
    QDoubleSpinBox *spn_min_height_ = nullptr;
    QSpinBox *spn_columns_ = nullptr;
    QSpinBox *spn_rows_ = nullptr;
    QDoubleSpinBox *spn_column_gap_ = nullptr;
    QDoubleSpinBox *spn_row_gap_ = nullptr;
    InsetsEditor cell_padding_;
    FxmSegmentedControl *cmb_cell_align_h_ = nullptr;
    FxmSegmentedControl *cmb_cell_align_v_ = nullptr;
    QWidget *table_extras_ = nullptr;
    QWidget *column_tracks_ = nullptr;
    QVBoxLayout *column_tracks_layout_ = nullptr;
    QWidget *row_tracks_ = nullptr;
    QVBoxLayout *row_tracks_layout_ = nullptr;

    /* Placement in parent */
    FxmSubsection *item_section_ = nullptr;
    QLabel *lbl_item_hint_ = nullptr;
    QWidget *item_settings_ = nullptr;
    QFormLayout *item_form_ = nullptr;
    QComboBox *cmb_role_ = nullptr;
    FxmSegmentedControl *cmb_item_width_ = nullptr;
    FxmSegmentedControl *cmb_item_height_ = nullptr;
    FxmSegmentedControl *cmb_item_align_h_ = nullptr;
    FxmSegmentedControl *cmb_item_align_v_ = nullptr;
    InsetsEditor margin_;
    QCheckBox *chk_collapse_ = nullptr;
    QWidget *cell_row_ = nullptr;
    QSpinBox *spn_cell_row_ = nullptr;
    QSpinBox *spn_cell_column_ = nullptr;
    QSpinBox *spn_row_span_ = nullptr;
    QSpinBox *spn_column_span_ = nullptr;

    /* Pins */
    FxmSubsection *pins_section_ = nullptr;
    QLabel *lbl_pins_hint_ = nullptr;
    QVBoxLayout *pins_list_ = nullptr;
    QWidget *pins_list_host_ = nullptr;
    QToolButton *btn_add_pin_ = nullptr;
};
