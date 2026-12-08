namespace {
constexpr int kTextAnimatorTreeKindRole = Qt::UserRole;
constexpr int kTextAnimatorTreeIndexRole = Qt::UserRole + 1;
constexpr int kTextAnimatorTreeKindProperty = 1;
constexpr int kTextAnimatorTreeKindSelector = 2;

QString text_animator_unit_label(TextAnimatorUnit unit)
{
    switch (unit) {
    case TextAnimatorUnit::Grapheme: return fxm_tr("OBSTitles.GraphemeClusters");
    case TextAnimatorUnit::Character: return fxm_tr("OBSTitles.Characters");
    case TextAnimatorUnit::CharacterExcludingSpaces: return fxm_tr("OBSTitles.CharactersExcludingSpaces");
    case TextAnimatorUnit::Word: return fxm_tr("OBSTitles.Words");
    case TextAnimatorUnit::Line: return fxm_tr("OBSTitles.Lines");
    case TextAnimatorUnit::Paragraph: return fxm_tr("OBSTitles.Paragraphs");
    case TextAnimatorUnit::RichTextRun: return fxm_tr("OBSTitles.RichTextRuns");
    case TextAnimatorUnit::WholeLayer: return fxm_tr("OBSTitles.WholeTextLayer");
    case TextAnimatorUnit::Sentence: return fxm_tr("OBSTitles.Sentences");
    }
    return fxm_tr("OBSTitles.GraphemeClusters");
}

QString text_animator_property_label(TextAnimatorPropertyType type)
{
    switch (type) {
    case TextAnimatorPropertyType::Position: return fxm_tr("OBSTitles.Position");
    case TextAnimatorPropertyType::AnchorPoint: return fxm_tr("OBSTitles.AnchorPoint");
    case TextAnimatorPropertyType::Scale: return fxm_tr("OBSTitles.Scale");
    case TextAnimatorPropertyType::Rotation: return fxm_tr("OBSTitles.Rotation");
    case TextAnimatorPropertyType::CharacterRotation: return fxm_tr("OBSTitles.CharacterRotation");
    case TextAnimatorPropertyType::Skew: return fxm_tr("OBSTitles.Skew");
    case TextAnimatorPropertyType::SkewAxis: return fxm_tr("OBSTitles.SkewAxis");
    case TextAnimatorPropertyType::Opacity: return fxm_tr("OBSTitles.Opacity");
    case TextAnimatorPropertyType::FontSize: return fxm_tr("OBSTitles.FontSize");
    case TextAnimatorPropertyType::HorizontalScale: return fxm_tr("OBSTitles.HorizontalScale");
    case TextAnimatorPropertyType::VerticalScale: return fxm_tr("OBSTitles.VerticalScale");
    case TextAnimatorPropertyType::Tracking: return fxm_tr("OBSTitles.Tracking2");
    case TextAnimatorPropertyType::BaselineShift: return fxm_tr("OBSTitles.BaselineShift");
    case TextAnimatorPropertyType::FillColor: return fxm_tr("OBSTitles.FillColor");
    case TextAnimatorPropertyType::FillOpacity: return fxm_tr("OBSTitles.FillOpacity");
    case TextAnimatorPropertyType::StrokeColor: return fxm_tr("OBSTitles.StrokeColor");
    case TextAnimatorPropertyType::StrokeWidth: return fxm_tr("OBSTitles.StrokeWidth");
    case TextAnimatorPropertyType::StrokeOpacity: return fxm_tr("OBSTitles.StrokeOpacity");
    case TextAnimatorPropertyType::LineSpacing: return fxm_tr("OBSTitles.LineSpacing");
    case TextAnimatorPropertyType::SpaceBeforeParagraph: return fxm_tr("OBSTitles.ParagraphSpaceBefore");
    case TextAnimatorPropertyType::SpaceAfterParagraph: return fxm_tr("OBSTitles.ParagraphSpaceAfter");
    case TextAnimatorPropertyType::WordSpacing: return fxm_tr("OBSTitles.WordSpacing");
    case TextAnimatorPropertyType::TextBoxPositionOffset: return fxm_tr("OBSTitles.TextBoxPositionOffset");
    case TextAnimatorPropertyType::TextBoxScale: return fxm_tr("OBSTitles.TextBoxScale");
    case TextAnimatorPropertyType::LineAlignmentOffset: return fxm_tr("OBSTitles.PerLineAlignmentOffset");
    case TextAnimatorPropertyType::Blur: return fxm_tr("OBSTitles.Blur");
    case TextAnimatorPropertyType::GlowIntensity: return fxm_tr("OBSTitles.GlowIntensity");
    case TextAnimatorPropertyType::ShadowOffset: return fxm_tr("OBSTitles.ShadowOffset");
    case TextAnimatorPropertyType::ShadowOpacity: return fxm_tr("OBSTitles.ShadowOpacity");
    case TextAnimatorPropertyType::CharacterVisibility: return fxm_tr("OBSTitles.CharacterVisibility");
    case TextAnimatorPropertyType::CharacterReveal: return fxm_tr("OBSTitles.CharacterReveal");
    case TextAnimatorPropertyType::CharacterReplacement: return fxm_tr("OBSTitles.CharacterReplacement");
    case TextAnimatorPropertyType::ScrambleAmount: return fxm_tr("OBSTitles.ScrambleAmount");
    }
    return fxm_tr("OBSTitles.Property");
}

QString text_selector_type_label(TextSelectorType type)
{
    switch (type) {
    case TextSelectorType::Range: return fxm_tr("OBSTitles.RangeSelector");
    case TextSelectorType::Procedural: return fxm_tr("OBSTitles.ProceduralSelector");
    case TextSelectorType::TextBased: return fxm_tr("OBSTitles.TextBasedSelector");
    case TextSelectorType::Wiggly: return fxm_tr("OBSTitles.WigglySelector");
    case TextSelectorType::Staggered: return fxm_tr("OBSTitles.StaggeredSelector");
    }
    return fxm_tr("OBSTitles.Selector");
}

QString text_selector_combination_label(TextSelectorCombinationMode mode)
{
    switch (mode) {
    case TextSelectorCombinationMode::Add: return fxm_tr("OBSTitles.Add");
    case TextSelectorCombinationMode::Subtract: return fxm_tr("OBSTitles.Subtract");
    case TextSelectorCombinationMode::Intersect: return fxm_tr("OBSTitles.BooleanIntersect");
    case TextSelectorCombinationMode::Difference: return fxm_tr("OBSTitles.Difference");
    case TextSelectorCombinationMode::Minimum: return fxm_tr("OBSTitles.Minimum");
    case TextSelectorCombinationMode::Maximum: return fxm_tr("OBSTitles.Maximum");
    case TextSelectorCombinationMode::Multiply: return fxm_tr("OBSTitles.BlendModeMultiply");
    }
    return fxm_tr("OBSTitles.BooleanIntersect");
}

QString text_change_behaviour_label(TextChangeBehaviour value)
{
    switch (value) {
    case TextChangeBehaviour::Restart: return fxm_tr("OBSTitles.RestartWhenTextChanges");
    case TextChangeBehaviour::ContinueLocalTime: return fxm_tr("OBSTitles.ContinueCurrentLocalTime");
    case TextChangeBehaviour::PreserveCompletion: return fxm_tr("OBSTitles.PreserveCompletionPercentage");
    case TextChangeBehaviour::AnimateNewOnly: return fxm_tr("OBSTitles.AnimateOnlyNewlyAddedText");
    case TextChangeBehaviour::AnimateRemovedOnly: return fxm_tr("OBSTitles.AnimateOnlyRemovedText");
    case TextChangeBehaviour::AnimateChangedOnly: return fxm_tr("OBSTitles.AnimateOnlyChangedText");
    case TextChangeBehaviour::ReevaluateFullText: return fxm_tr("OBSTitles.ReEvaluateFullText");
    }
    return fxm_tr("OBSTitles.ReEvaluateFullText");
}

TextAnimatorProperty make_default_text_animator_property(TextAnimatorPropertyType type,
                                                         const std::string &animator_id,
                                                         size_t ordinal)
{
    TextAnimatorProperty property;
    property.type = type;
    property.name = text_animator_property_label(type).toStdString();
    property.id = make_text_animator_id("property", animator_id + ':' + property.name,
                                        ordinal);
    property.value.name = property.name + ".value";
    property.secondary.name = property.name + ".secondary";
    property.tertiary.name = property.name + ".tertiary";
    property.quaternary.name = property.name + ".quaternary";
    switch (type) {
    case TextAnimatorPropertyType::Scale:
    case TextAnimatorPropertyType::TextBoxScale:
        property.value.static_value = 1.0;
        property.secondary.static_value = 1.0;
        break;
    case TextAnimatorPropertyType::HorizontalScale:
    case TextAnimatorPropertyType::VerticalScale:
    case TextAnimatorPropertyType::Opacity:
    case TextAnimatorPropertyType::FillOpacity:
    case TextAnimatorPropertyType::StrokeOpacity:
    case TextAnimatorPropertyType::ShadowOpacity:
    case TextAnimatorPropertyType::CharacterVisibility:
    case TextAnimatorPropertyType::CharacterReveal:
        property.value.static_value = 1.0;
        break;
    case TextAnimatorPropertyType::FillColor:
    case TextAnimatorPropertyType::StrokeColor:
        property.value.static_value = 255.0;
        property.secondary.static_value = 255.0;
        property.tertiary.static_value = 255.0;
        property.quaternary.static_value = 255.0;
        break;
    default:
        break;
    }
    return property;
}

TextSelector make_default_text_selector(TextSelectorType type,
                                        const std::string &animator_id,
                                        size_t ordinal)
{
    TextSelector selector;
    selector.type = type;
    selector.id = make_text_animator_id("selector", animator_id, ordinal);
    selector.name = text_selector_type_label(type).toStdString() + " " +
                    std::to_string(ordinal + 1);
    selector.combination = TextSelectorCombinationMode::Intersect;
    selector.based_on = TextAnimatorUnit::Grapheme;
    selector.start.static_value = 0.0;
    selector.end.static_value = 100.0;
    selector.amount.static_value = 100.0;
    selector.smoothness.static_value = 100.0;
    return selector;
}

bool text_animator_property_is_color(TextAnimatorPropertyType type)
{
    return type == TextAnimatorPropertyType::FillColor ||
           type == TextAnimatorPropertyType::StrokeColor;
}

int text_animator_property_component_count(TextAnimatorPropertyType type)
{
    if (text_animator_property_is_color(type)) return 4;
    switch (type) {
    case TextAnimatorPropertyType::Position:
    case TextAnimatorPropertyType::AnchorPoint:
    case TextAnimatorPropertyType::Scale:
    case TextAnimatorPropertyType::TextBoxPositionOffset:
    case TextAnimatorPropertyType::TextBoxScale:
    case TextAnimatorPropertyType::LineAlignmentOffset:
    case TextAnimatorPropertyType::ShadowOffset:
        return 2;
    default:
        return 1;
    }
}

/* The add menu groups the long property list by what it changes. */
struct TextAnimatorPropertyGroup {
    const char *title;
    std::vector<TextAnimatorPropertyType> types;
};

const std::vector<TextAnimatorPropertyGroup> &text_animator_property_groups()
{
    using T = TextAnimatorPropertyType;
    static const std::vector<TextAnimatorPropertyGroup> groups = {
        {"OBSTitles.Transform", {T::Position, T::AnchorPoint, T::Scale, T::HorizontalScale,
                       T::VerticalScale, T::Rotation, T::CharacterRotation, T::Skew,
                       T::SkewAxis}},
        {"OBSTitles.Appearance", {T::Opacity, T::FillColor, T::FillOpacity, T::StrokeColor,
                        T::StrokeWidth, T::StrokeOpacity, T::Blur, T::GlowIntensity,
                        T::ShadowOffset, T::ShadowOpacity}},
        {"OBSTitles.TypographyAndSpacing", {T::FontSize, T::Tracking, T::WordSpacing,
                                    T::BaselineShift, T::LineSpacing,
                                    T::SpaceBeforeParagraph, T::SpaceAfterParagraph,
                                    T::LineAlignmentOffset, T::TextBoxPositionOffset,
                                    T::TextBoxScale}},
        {"OBSTitles.Reveal", {T::CharacterVisibility, T::CharacterReveal, T::CharacterReplacement,
                    T::ScrambleAmount}},
    };
    return groups;
}

QString text_animator_component_label(TextAnimatorPropertyType type, int component)
{
    if (text_animator_property_is_color(type)) {
        static const char *labels[] = {"OBSTitles.Alpha", "OBSTitles.Red", "OBSTitles.Green", "OBSTitles.Blue"};
        return fxm_tr(labels[std::clamp(component, 0, 3)]);
    }
    if (text_animator_property_component_count(type) == 2)
        return component == 0 ? QStringLiteral("X") : QStringLiteral("Y");
    return fxm_tr("OBSTitles.ChartValue");
}
}

void PropertiesPanel::build_text_animator_section(QWidget *parent,
                                                  QVBoxLayout *panel_layout)
{
    if (!parent || !panel_layout)
        return;
    const QPalette palette = qApp->palette();
    const QColor section_bg = palette.color(QPalette::Window).lightness() < 128
        ? palette.color(QPalette::Window).lighter(112)
        : palette.color(QPalette::Window).darker(104);
    text_animators_box_ = new QGroupBox(fxm_tr("OBSTitles.TextAnimators"), parent);
    text_animators_box_->setStyleSheet(QStringLiteral(
        "QGroupBox{background:%1;border:none;margin:0;padding:0;font-size:11px;}"
        "QGroupBox::title{subcontrol-origin:margin;left:14px;top:8px;padding:0;background:transparent;}"
        "QLabel{font-size:11px;background:transparent;}")
        .arg(section_bg.name(QColor::HexRgb)));
    auto *layout = new QVBoxLayout(text_animators_box_);
    layout->setContentsMargins(10, 8, 10, 10);
    layout->setSpacing(6);

    /* ── Add ── */
    btn_text_animator_add_ = new QPushButton(fxm_tr("OBSTitles.AddAnimator"), text_animators_box_);
    btn_text_animator_add_->setIcon(fxm_icon("add.svg", palette.color(QPalette::HighlightedText)));
    btn_text_animator_add_->setToolTip(QStringLiteral(
        "Add a blank animator, a ready-made entrance or exit, or import a preset file."));
    fxm_style_primary_button(btn_text_animator_add_);
    layout->addWidget(btn_text_animator_add_);

    lbl_text_animators_empty_ = fxm_make_inspector_hint(QStringLiteral(
        "No animators yet. An animator moves, fades or restyles the text character by "
        "character, word by word or line by line."), text_animators_box_);
    layout->addWidget(lbl_text_animators_empty_);

    /* ── Animator list ── */
    text_animator_detail_ = new QWidget(text_animators_box_);
    auto *detail = new QVBoxLayout(text_animator_detail_);
    detail->setContentsMargins(0, 0, 0, 0);
    detail->setSpacing(6);
    layout->addWidget(text_animator_detail_);

    lst_text_animators_ = new QListWidget(text_animator_detail_);
    lst_text_animators_->setSelectionMode(QAbstractItemView::SingleSelection);
    lst_text_animators_->setToolTip(QStringLiteral(
        "Tick to switch an animator on or off. Animators apply from top to bottom."));
    fxm_style_inspector_list(lst_text_animators_);
    detail->addWidget(lst_text_animators_);

    auto *animator_actions = new QHBoxLayout();
    animator_actions->setSpacing(3);
    btn_text_animator_duplicate_ = fxm_make_tool_button("duplicate.svg", QString(),
        fxm_tr("OBSTitles.DuplicateAnimator"), text_animator_detail_);
    btn_text_animator_up_ = fxm_make_tool_button("move-up.svg", QString(),
        fxm_tr("OBSTitles.MoveAnimatorUp"), text_animator_detail_);
    btn_text_animator_down_ = fxm_make_tool_button("move-down.svg", QString(),
        fxm_tr("OBSTitles.MoveAnimatorDown"), text_animator_detail_);
    btn_text_animator_save_preset_ = fxm_make_tool_button("save.svg", QString(),
        fxm_tr("OBSTitles.SaveAnimatorAsAReusablePreset"), text_animator_detail_);
    btn_text_animator_delete_ = fxm_make_tool_button("delete.svg", QString(),
        fxm_tr("OBSTitles.DeleteAnimator"), text_animator_detail_);
    animator_actions->addWidget(btn_text_animator_duplicate_);
    animator_actions->addWidget(btn_text_animator_up_);
    animator_actions->addWidget(btn_text_animator_down_);
    animator_actions->addWidget(btn_text_animator_save_preset_);
    animator_actions->addStretch(1);
    animator_actions->addWidget(btn_text_animator_delete_);
    detail->addLayout(animator_actions);

    /* ── Settings of the selected animator ── */
    auto *settings = new FxmSubsection(fxm_tr("OBSTitles.AnimatorSettings"),
                                       QStringLiteral("textanimator.settings"),
                                       text_animator_detail_);
    auto *settings_host = new QWidget(settings);
    auto *animator_form = fxm_make_inspector_form(settings_host);
    edt_text_animator_name_ = new QLineEdit(settings_host);
    cmb_text_animator_granularity_ = new QComboBox(settings_host);
    for (int i = (int)TextAnimatorUnit::Grapheme; i <= (int)TextAnimatorUnit::Sentence; ++i)
        cmb_text_animator_granularity_->addItem(
            text_animator_unit_label((TextAnimatorUnit)i), i);
    cmb_text_animator_granularity_->setToolTip(QStringLiteral(
        "The unit this animator treats as one piece."));
    seg_text_animator_blend_ = new FxmSegmentedControl(settings_host);
    seg_text_animator_blend_->addOption(fxm_tr("OBSTitles.Add"), nullptr,
        fxm_tr("OBSTitles.AddToTheResultOfTheAnimators"));
    seg_text_animator_blend_->addOption(fxm_tr("OBSTitles.Replace"), nullptr,
        fxm_tr("OBSTitles.ReplaceTheResultOfTheAnimatorsAbove"));
    seg_text_animator_blend_->addOption(fxm_tr("OBSTitles.BlendModeMultiply"), nullptr,
        fxm_tr("OBSTitles.MultiplyWithTheResultOfTheAnimators"));
    cmb_text_animator_change_behaviour_ = new QComboBox(settings_host);
    for (int i = (int)TextChangeBehaviour::Restart;
         i <= (int)TextChangeBehaviour::ReevaluateFullText; ++i)
        cmb_text_animator_change_behaviour_->addItem(
            text_change_behaviour_label((TextChangeBehaviour)i), i);
    cmb_text_animator_change_behaviour_->setToolTip(QStringLiteral(
        "What the animation does when the text changes, for example from a Live Text Cue."));
    for (QComboBox *combo : {cmb_text_animator_granularity_, cmb_text_animator_change_behaviour_}) {
        combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        combo->setMinimumContentsLength(4);
    }
    fxm_add_inspector_row(animator_form, fxm_tr("OBSTitles.Name"), edt_text_animator_name_);
    fxm_add_inspector_row(animator_form, fxm_tr("OBSTitles.AnimateBy"), cmb_text_animator_granularity_);
    fxm_add_inspector_row(animator_form, fxm_tr("OBSTitles.Blend"), seg_text_animator_blend_);
    fxm_add_inspector_row(animator_form, fxm_tr("OBSTitles.OnNewText"), cmb_text_animator_change_behaviour_);
    settings->body()->addWidget(settings_host);
    chk_text_animator_transform_as_unit_ = new FxmSwitch(
        fxm_tr("OBSTitles.TransformEachUnitAsOnePiece"), settings);
    chk_text_animator_transform_as_unit_->setToolTip(QStringLiteral(
        "Use one shared transform origin for every glyph in the selected word, "
        "line, sentence, paragraph, or rich-text run."));
    settings->body()->addWidget(chk_text_animator_transform_as_unit_);
    detail->addWidget(settings);

    /* ── Properties and selectors ── */
    auto make_item_block = [this, detail](const QString &title, const QString &key,
                                          const QString &button_tip, const QString &list_tip,
                                          const QString &empty_text, QToolButton **button,
                                          QLabel **empty, QListWidget **list) {
        auto *block = new FxmSubsection(title, key, text_animator_detail_);
        *button = fxm_make_tool_button("add.svg", QStringLiteral("Add"), button_tip, block);
        block->addHeaderWidget(*button);
        *empty = fxm_make_inspector_hint(empty_text, block);
        block->body()->addWidget(*empty);
        *list = new QListWidget(block);
        (*list)->setSelectionMode(QAbstractItemView::SingleSelection);
        (*list)->setToolTip(list_tip);
        fxm_style_inspector_list(*list);
        block->body()->addWidget(*list);
        detail->addWidget(block);
        return block;
    };
    sec_text_animator_properties_ = make_item_block(
        QStringLiteral("Properties"), QStringLiteral("textanimator.properties"),
        fxm_tr("OBSTitles.AddAPropertyToAnimate"),
        fxm_tr("OBSTitles.WhatChangesTickToSwitchAProperty"),
        fxm_tr("OBSTitles.NothingChangesYetAddAPropertySuch"),
        &btn_text_animator_add_property_, &lbl_text_animator_properties_empty_,
        &lst_text_animator_properties_);
    sec_text_animator_selectors_ = make_item_block(
        QStringLiteral("Selectors"), QStringLiteral("textanimator.selectors"),
        fxm_tr("OBSTitles.AddASelector"),
        fxm_tr("OBSTitles.WhichTextIsAffectedTickToSwitch"),
        QStringLiteral("The properties affect all of the text. Add a selector to sweep "
                       "across it or to pick parts of it."),
        &btn_text_animator_add_selector_, &lbl_text_animator_selectors_empty_,
        &lst_text_animator_selectors_);

    /* ── Selected property or selector ── */
    sec_text_animator_item_ = new FxmSubsection(QString(), QStringLiteral("textanimator.item"),
                                                text_animator_detail_);
    btn_text_animator_item_up_ = fxm_make_tool_button("move-up.svg", QString(),
        fxm_tr("OBSTitles.MoveUp2"), sec_text_animator_item_);
    btn_text_animator_item_down_ = fxm_make_tool_button("move-down.svg", QString(),
        fxm_tr("OBSTitles.MoveDown2"), sec_text_animator_item_);
    btn_text_animator_delete_item_ = fxm_make_tool_button("delete.svg", QString(),
        QStringLiteral("Delete"), sec_text_animator_item_);
    sec_text_animator_item_->addHeaderWidget(btn_text_animator_item_up_);
    sec_text_animator_item_->addHeaderWidget(btn_text_animator_item_down_);
    sec_text_animator_item_->addHeaderWidget(btn_text_animator_delete_item_);
    text_animator_item_editor_host_ = new QWidget(sec_text_animator_item_);
    auto *editor_layout = new QVBoxLayout(text_animator_item_editor_host_);
    editor_layout->setContentsMargins(0, 0, 0, 0);
    editor_layout->setSpacing(0);
    sec_text_animator_item_->body()->addWidget(text_animator_item_editor_host_);
    detail->addWidget(sec_text_animator_item_);
    fxm_add_panel_section(panel_layout, text_animators_box_);

    connect(lst_text_animators_, &QListWidget::currentRowChanged,
            this, [this](int) {
                if (loading_values_) return;
                load_text_animator_details();
            });
    /* Rebuilding a list from inside its own signal is unsafe, so check box
     * changes are applied on the next turn of the event loop. */
    connect(lst_text_animators_, &QListWidget::itemChanged, this,
            [this](QListWidgetItem *item) {
                if (loading_values_) return;
                const std::string id = item->data(Qt::UserRole).toString().toStdString();
                const bool enabled = item->checkState() == Qt::Checked;
                QTimer::singleShot(0, this, [this, id, enabled]() {
                    set_text_animator_enabled(id, enabled);
                });
            });
    auto bind_item_list = [this](QListWidget *list, QListWidget *other) {
        connect(list, &QListWidget::currentItemChanged, this,
                [this, other](QListWidgetItem *item, QListWidgetItem *) {
                    if (loading_values_ || !item) return;
                    text_animator_item_id_ = item->data(Qt::UserRole).toString().toStdString();
                    {
                        const QSignalBlocker blocker(other);
                        other->setCurrentRow(-1);
                        other->clearSelection();
                    }
                    rebuild_text_animator_item_editor();
                });
        connect(list, &QListWidget::itemChanged, this,
                [this](QListWidgetItem *item) {
                    if (loading_values_) return;
                    const std::string id = item->data(Qt::UserRole).toString().toStdString();
                    const bool enabled = item->checkState() == Qt::Checked;
                    QTimer::singleShot(0, this, [this, id, enabled]() {
                        set_text_animator_item_enabled(id, enabled);
                    });
                });
    };
    bind_item_list(lst_text_animator_properties_, lst_text_animator_selectors_);
    bind_item_list(lst_text_animator_selectors_, lst_text_animator_properties_);

    connect(btn_text_animator_duplicate_, &QToolButton::clicked, this, [this]() {
        TextAnimator *source = selected_text_animator();
        if (!layer_ || !source || loading_values_) return;
        TextAnimator copy = *source;
        const size_t ordinal = layer_->text_animators.animators.size();
        copy.id = make_text_animator_id("animator", source->id + ":duplicate", ordinal);
        copy.name += " Copy";
        /* A duplicate is an independent editable animator. Keeping the same
         * transition binding would make one descriptor drive two runtime
         * animators and double every visual property after the next sync. */
        copy.transition_managed = false;
        copy.transition_id.clear();
        copy.transition_binding_signature = 0;
        for (size_t i = 0; i < copy.properties.size(); ++i)
            copy.properties[i].id = make_text_animator_id("property", copy.id, i);
        for (size_t i = 0; i < copy.selectors.size(); ++i)
            copy.selectors[i].id = make_text_animator_id("selector", copy.id, i);
        layer_->text_animators.animators.push_back(std::move(copy));
        refresh_text_animator_controls();
        lst_text_animators_->setCurrentRow((int)ordinal);
        emit property_changed(true);
    });
    connect(btn_text_animator_delete_, &QToolButton::clicked, this, [this]() {
        if (!layer_ || loading_values_) return;
        const int row = lst_text_animators_ ? lst_text_animators_->currentRow() : -1;
        if (row < 0 || row >= (int)layer_->text_animators.animators.size()) return;
        const TextAnimator removed = layer_->text_animators.animators[(size_t)row];
        if (removed.transition_managed && !removed.transition_id.empty()) {
            layer_->transitions.erase(std::remove_if(
                layer_->transitions.begin(), layer_->transitions.end(),
                [&](const LayerTransition &transition) {
                    return transition.id == removed.transition_id;
                }), layer_->transitions.end());
        }
        layer_->text_animators.animators.erase(layer_->text_animators.animators.begin() + row);
        refresh_text_animator_controls();
        if (lst_text_animators_->count() > 0)
            lst_text_animators_->setCurrentRow(std::min(row, lst_text_animators_->count() - 1));
        emit property_changed(true);
    });
    auto move_animator = [this](int direction) {
        if (!layer_ || loading_values_) return;
        const int row = lst_text_animators_ ? lst_text_animators_->currentRow() : -1;
        const int target = row + direction;
        auto &items = layer_->text_animators.animators;
        if (row < 0 || target < 0 || row >= (int)items.size() || target >= (int)items.size()) return;
        std::swap(items[(size_t)row], items[(size_t)target]);
        refresh_text_animator_controls();
        lst_text_animators_->setCurrentRow(target);
        emit property_changed(true);
    };
    connect(btn_text_animator_up_, &QToolButton::clicked, this,
            [move_animator]() { move_animator(-1); });
    connect(btn_text_animator_down_, &QToolButton::clicked, this,
            [move_animator]() { move_animator(1); });

    connect(edt_text_animator_name_, &QLineEdit::editingFinished, this, [this]() {
        TextAnimator *animator = selected_text_animator();
        if (!animator || loading_values_) return;
        const std::string next = edt_text_animator_name_->text().trimmed().left(256).toStdString();
        if (next.empty() || next == animator->name) return;
        animator->name = next;
        notify_text_animator_changed(true);
    });
    connect(chk_text_animator_transform_as_unit_, &QCheckBox::toggled,
            this, [this](bool enabled) {
                TextAnimator *animator = selected_text_animator();
                if (!animator || loading_values_) return;
                animator->transform_as_unit = enabled;
                notify_text_animator_changed(false);
            });
    connect(seg_text_animator_blend_, &FxmSegmentedControl::selected,
            this, [this](int index) {
                TextAnimator *animator = selected_text_animator();
                if (!animator || loading_values_) return;
                animator->blend_mode = (TextAnimatorBlendMode)index;
                notify_text_animator_changed(false);
            });
    connect(cmb_text_animator_granularity_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, [this](int) {
                TextAnimator *animator = selected_text_animator();
                if (!animator || loading_values_) return;
                animator->granularity = (TextAnimatorUnit)cmb_text_animator_granularity_->currentData().toInt();
                notify_text_animator_changed(false);
            });
    connect(cmb_text_animator_change_behaviour_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, [this](int) {
                TextAnimator *animator = selected_text_animator();
                if (!animator || loading_values_) return;
                animator->change_behaviour = (TextChangeBehaviour)cmb_text_animator_change_behaviour_->currentData().toInt();
                notify_text_animator_changed(false);
            });

    connect(btn_text_animator_add_property_, &QToolButton::clicked, this, [this]() {
        if (!selected_text_animator() || loading_values_) return;
        QMenu menu(btn_text_animator_add_property_);
        for (const TextAnimatorPropertyGroup &group : text_animator_property_groups()) {
            QMenu *sub = menu.addMenu(fxm_tr(group.title));
            for (TextAnimatorPropertyType type : group.types)
                sub->addAction(text_animator_property_label(type))->setData((int)type);
        }
        QAction *selected = menu.exec(btn_text_animator_add_property_->mapToGlobal(
            QPoint(0, btn_text_animator_add_property_->height())));
        TextAnimator *animator = selected_text_animator();
        if (!selected || !animator) return;
        const auto type = (TextAnimatorPropertyType)selected->data().toInt();
        animator->properties.push_back(make_default_text_animator_property(
            type, animator->id, animator->properties.size()));
        text_animator_item_id_ = animator->properties.back().id;
        sec_text_animator_properties_->setExpanded(true);
        notify_text_animator_changed(true);
    });
    connect(btn_text_animator_add_selector_, &QToolButton::clicked, this, [this]() {
        if (!selected_text_animator() || loading_values_) return;
        QMenu menu(btn_text_animator_add_selector_);
        for (int value = (int)TextSelectorType::Range;
             value <= (int)TextSelectorType::Staggered; ++value) {
            QAction *action = menu.addAction(text_selector_type_label((TextSelectorType)value));
            action->setData(value);
        }
        QAction *selected = menu.exec(btn_text_animator_add_selector_->mapToGlobal(
            QPoint(0, btn_text_animator_add_selector_->height())));
        TextAnimator *animator = selected_text_animator();
        if (!selected || !animator) return;
        const auto type = (TextSelectorType)selected->data().toInt();
        animator->selectors.push_back(make_default_text_selector(
            type, animator->id, animator->selectors.size()));
        text_animator_item_id_ = animator->selectors.back().id;
        sec_text_animator_selectors_->setExpanded(true);
        notify_text_animator_changed(true);
    });
    connect(btn_text_animator_delete_item_, &QToolButton::clicked, this, [this]() {
        TextAnimator *animator = selected_text_animator();
        if (!animator || loading_values_) return;
        if (TextAnimatorProperty *property = selected_text_animator_property())
            animator->properties.erase(animator->properties.begin() +
                                       (property - animator->properties.data()));
        else if (TextSelector *selector = selected_text_animator_selector())
            animator->selectors.erase(animator->selectors.begin() +
                                      (selector - animator->selectors.data()));
        else
            return;
        text_animator_item_id_.clear();
        notify_text_animator_changed(true);
    });
    auto move_item = [this](int direction) {
        TextAnimator *animator = selected_text_animator();
        if (!animator || loading_values_) return;
        auto shift = [direction](auto &items, auto *item) {
            const std::ptrdiff_t index = item - items.data();
            const std::ptrdiff_t target = index + direction;
            if (target < 0 || target >= (std::ptrdiff_t)items.size()) return false;
            std::swap(items[(size_t)index], items[(size_t)target]);
            return true;
        };
        bool moved = false;
        if (TextAnimatorProperty *property = selected_text_animator_property())
            moved = shift(animator->properties, property);
        else if (TextSelector *selector = selected_text_animator_selector())
            moved = shift(animator->selectors, selector);
        if (moved)
            notify_text_animator_changed(true);
    };
    connect(btn_text_animator_item_up_, &QToolButton::clicked, this,
            [move_item]() { move_item(-1); });
    connect(btn_text_animator_item_down_, &QToolButton::clicked, this,
            [move_item]() { move_item(1); });

    /* Built-ins are converted to concrete editable structures immediately.
     * The existing Effects & Presets browser keeps its names/categories and
     * reaches the same factory through apply_transition_preset_to_layer(). */
    connect(btn_text_animator_add_, &QPushButton::clicked, this, [this]() {
        if (!layer_ || loading_values_) return;
        QMenu menu(btn_text_animator_add_);
        menu.addAction(fxm_tr("OBSTitles.BlankAnimator"))->setData(-2);
        menu.addSeparator();
        struct Builtin { const char *id; const char *name; bool exit_animation; };
        const Builtin builtins[] = {
            {"text.fade", "OBSTitles.FadeIn2", false}, {"text.slide-in", "OBSTitles.SlideIn", false},
            {"text.scale", "OBSTitles.ScaleIn", false}, {"text.blur", "OBSTitles.BlurIn", false},
            {"text.wipe", "OBSTitles.CharacterReveal", false},
            {"text.blur-slide-in", "OBSTitles.BlurSlideIn", false},
            {"text.fade", "OBSTitles.FadeOut2", true}, {"text.slide-in", "OBSTitles.SlideOut", true},
            {"text.scale", "OBSTitles.ScaleOut", true}, {"text.blur", "OBSTitles.BlurOut", true},
            {"text.wipe", "OBSTitles.CharacterDisappear", true},
            {"text.blur-slide-in", "OBSTitles.BlurSlideOut", true}
        };
        QMenu *entrances = menu.addMenu(fxm_tr("OBSTitles.EntrancePresets"));
        QMenu *exits = menu.addMenu(fxm_tr("OBSTitles.ExitPresets"));
        for (int i = 0; i < (int)(sizeof(builtins) / sizeof(builtins[0])); ++i)
            (builtins[i].exit_animation ? exits : entrances)
                ->addAction(fxm_tr(builtins[i].name))->setData(i);
        menu.addSeparator();
        menu.addAction(fxm_tr("OBSTitles.ImportPresetFile"))->setData(-1);
        QAction *selected = menu.exec(btn_text_animator_add_->mapToGlobal(
            QPoint(0, btn_text_animator_add_->height())));
        if (!selected || !layer_) return;
        const int selected_index = selected->data().toInt();
        const size_t ordinal = layer_->text_animators.animators.size();
        TextAnimator animator;
        if (selected_index == -2) {
            animator.name = QStringLiteral("Animator %1").arg(ordinal + 1).toStdString();
            animator.granularity = TextAnimatorUnit::Grapheme;
            animator.change_behaviour = TextChangeBehaviour::ReevaluateFullText;
            animator.id = make_text_animator_id("animator", layer_->id, ordinal);
        } else if (selected_index == -1) {
            const QString path = QFileDialog::getOpenFileName(
                this, fxm_tr("OBSTitles.ImportTextAnimatorPreset"), QString(),
                QStringLiteral("FXM Text Animator Preset (*.fxmtextanim *.json)"));
            if (path.isEmpty()) return;
            TextAnimatorPresetMetadata metadata;
            std::string error;
            if (!load_text_animator_preset_file(path.toStdString(), &metadata,
                                                &animator, &error)) {
                QMessageBox::warning(this, fxm_tr("OBSTitles.ImportTextAnimatorPreset"),
                                     QString::fromStdString(error));
                return;
            }
            if (!metadata.name.empty()) animator.name = metadata.name;
        } else {
            const Builtin &preset = builtins[selected_index];
            const double layer_duration = std::max(1.0 / 240.0,
                                                   layer_->out_time - layer_->in_time);
            animator = make_builtin_text_animator_preset(
                preset.id, std::min(0.75, layer_duration),
                preset.exit_animation, layer_duration);
            animator.name = fxm_tr(preset.name).toStdString();
        }
        if (selected_index != -2)
            reseed_text_animator_ids(animator, layer_->id, ordinal);
        layer_->text_animators.animators.push_back(std::move(animator));
        refresh_text_animator_controls();
        lst_text_animators_->setCurrentRow((int)ordinal);
        emit property_changed(true);
    });
    connect(btn_text_animator_save_preset_, &QToolButton::clicked, this, [this]() {
        TextAnimator *animator = selected_text_animator();
        if (!animator || loading_values_) return;
        QString suggested = QString::fromStdString(animator->name).trimmed();
        if (suggested.isEmpty()) suggested = fxm_tr("OBSTitles.TextAnimator");
        suggested = fxm_safe_file_name(suggested, QStringLiteral("-"));
        QString path = QFileDialog::getSaveFileName(
            this, fxm_tr("OBSTitles.SaveTextAnimatorPreset"),
            suggested + QStringLiteral(".fxmtextanim"),
            QStringLiteral("FXM Text Animator Preset (*.fxmtextanim)"));
        if (path.isEmpty()) return;
        if (!path.endsWith(QStringLiteral(".fxmtextanim"), Qt::CaseInsensitive))
            path += QStringLiteral(".fxmtextanim");
        animator = selected_text_animator();
        if (!animator) return;
        TextAnimatorPresetMetadata metadata;
        metadata.name = animator->name;
        metadata.category = "Custom";
        metadata.description = "Editable FXM Text Animator preset";
        metadata.identifier = animator->preset_id;
        std::string error;
        if (!save_text_animator_preset_file(path.toStdString(), metadata,
                                            *animator, &error)) {
            QMessageBox::warning(this, fxm_tr("OBSTitles.SaveTextAnimatorPreset"),
                                 QString::fromStdString(error));
        }
    });
}

void PropertiesPanel::set_text_animator_enabled(const std::string &animator_id,
                                                bool enabled)
{
    if (!layer_) return;
    for (TextAnimator &animator : layer_->text_animators.animators) {
        if (animator.id != animator_id || animator.enabled == enabled)
            continue;
        animator.enabled = enabled;
        if (animator.transition_managed) {
            for (LayerTransition &transition : layer_->transitions)
                if (transition.id == animator.transition_id)
                    transition.enabled = enabled;
        }
        notify_text_animator_changed(true);
        return;
    }
}

void PropertiesPanel::set_text_animator_item_enabled(const std::string &item_id,
                                                     bool enabled)
{
    TextAnimator *animator = selected_text_animator();
    if (!animator) return;
    for (TextAnimatorProperty &property : animator->properties) {
        if (property.id == item_id && property.enabled != enabled) {
            property.enabled = enabled;
            notify_text_animator_changed(true);
            return;
        }
    }
    for (TextSelector &selector : animator->selectors) {
        if (selector.id == item_id && selector.enabled != enabled) {
            selector.enabled = enabled;
            notify_text_animator_changed(true);
            return;
        }
    }
}

TextAnimator *PropertiesPanel::selected_text_animator()
{
    if (!layer_ || !lst_text_animators_)
        return nullptr;
    const int row = lst_text_animators_->currentRow();
    if (row < 0 || row >= (int)layer_->text_animators.animators.size())
        return nullptr;
    return &layer_->text_animators.animators[(size_t)row];
}

TextAnimatorProperty *PropertiesPanel::selected_text_animator_property()
{
    TextAnimator *animator = selected_text_animator();
    if (!animator)
        return nullptr;
    for (TextAnimatorProperty &property : animator->properties)
        if (property.id == text_animator_item_id_)
            return &property;
    return nullptr;
}

TextSelector *PropertiesPanel::selected_text_animator_selector()
{
    TextAnimator *animator = selected_text_animator();
    if (!animator)
        return nullptr;
    for (TextSelector &selector : animator->selectors)
        if (selector.id == text_animator_item_id_)
            return &selector;
    return nullptr;
}

void PropertiesPanel::notify_text_animator_changed(bool rebuild)
{
    if (loading_values_)
        return;
    if (rebuild)
        refresh_text_animator_controls();
    else
        rebuild_text_animator_item_editor();
    emit property_changed(true);
}

void PropertiesPanel::refresh_text_animator_controls()
{
    if (!text_animators_box_ || !lst_text_animators_)
        return;
    const bool previous_loading = loading_values_;
    loading_values_ = true;
    const int requested_row = lst_text_animators_->currentRow();
    {
        const QSignalBlocker blocker(lst_text_animators_);
        lst_text_animators_->clear();
        if (layer_) {
            for (const TextAnimator &animator : layer_->text_animators.animators) {
                auto *item = new QListWidgetItem(QString::fromStdString(animator.name),
                                                 lst_text_animators_);
                item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
                item->setCheckState(animator.enabled ? Qt::Checked : Qt::Unchecked);
                item->setData(Qt::UserRole, QString::fromStdString(animator.id));
                if (!animator.preset_id.empty())
                    item->setToolTip(fxm_tr("OBSTitles.PresetTooltip").arg(
                        QString::fromStdString(animator.preset_id)));
            }
        }
        if (lst_text_animators_->count() > 0)
            lst_text_animators_->setCurrentRow(std::clamp(requested_row, 0,
                                              lst_text_animators_->count() - 1));
    }
    fxm_fit_list_height(lst_text_animators_, 1, 6);
    loading_values_ = previous_loading;
    load_text_animator_details();
}

/* Everything below the animator list, for the selected animator. */
void PropertiesPanel::load_text_animator_details()
{
    if (!text_animator_detail_)
        return;
    const bool previous_loading = loading_values_;
    loading_values_ = true;
    TextAnimator *animator = selected_text_animator();
    text_animator_detail_->setVisible(animator != nullptr);
    lbl_text_animators_empty_->setVisible(animator == nullptr);
    if (animator) {
        const int row = lst_text_animators_->currentRow();
        btn_text_animator_up_->setEnabled(row > 0);
        btn_text_animator_down_->setEnabled(row + 1 < lst_text_animators_->count());
        edt_text_animator_name_->setText(QString::fromStdString(animator->name));
        chk_text_animator_transform_as_unit_->setChecked(animator->transform_as_unit);
        seg_text_animator_blend_->setCurrentIndex((int)animator->blend_mode);
        cmb_text_animator_granularity_->setCurrentIndex(std::max(0,
            cmb_text_animator_granularity_->findData((int)animator->granularity)));
        cmb_text_animator_change_behaviour_->setCurrentIndex(std::max(0,
            cmb_text_animator_change_behaviour_->findData((int)animator->change_behaviour)));

        /* Keep the selected item while it exists, otherwise take the first. */
        if (!selected_text_animator_property() && !selected_text_animator_selector()) {
            if (!animator->properties.empty())
                text_animator_item_id_ = animator->properties.front().id;
            else if (!animator->selectors.empty())
                text_animator_item_id_ = animator->selectors.front().id;
            else
                text_animator_item_id_.clear();
        }
    }

    auto fill = [this](QListWidget *list, const auto *items) {
        const QSignalBlocker blocker(list);
        list->clear();
        if (items) {
            for (const auto &entry : *items) {
                auto *item = new QListWidgetItem(QString::fromStdString(entry.name), list);
                item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
                item->setCheckState(entry.enabled ? Qt::Checked : Qt::Unchecked);
                item->setData(Qt::UserRole, QString::fromStdString(entry.id));
                if (entry.id == text_animator_item_id_)
                    list->setCurrentItem(item);
            }
        }
        list->setVisible(list->count() > 0);
        fxm_fit_list_height(list, 1, 6);
    };
    fill(lst_text_animator_properties_, animator ? &animator->properties : nullptr);
    fill(lst_text_animator_selectors_, animator ? &animator->selectors : nullptr);
    lbl_text_animator_properties_empty_->setVisible(animator && animator->properties.empty());
    lbl_text_animator_selectors_empty_->setVisible(animator && animator->selectors.empty());
    sec_text_animator_properties_->setTitle(animator && !animator->properties.empty()
        ? fxm_tr("OBSTitles.Properties2").arg(animator->properties.size())
        : QStringLiteral("Properties"));
    sec_text_animator_selectors_->setTitle(animator && !animator->selectors.empty()
        ? fxm_tr("OBSTitles.Selectors").arg(animator->selectors.size())
        : QStringLiteral("Selectors"));
    loading_values_ = previous_loading;
    rebuild_text_animator_item_editor();
}

void PropertiesPanel::rebuild_text_animator_item_editor()
{
    if (!text_animator_item_editor_host_)
        return;
    auto *host_layout = qobject_cast<QVBoxLayout *>(text_animator_item_editor_host_->layout());
    if (text_animator_item_editor_) {
        /* The sender of the signal that asked for the rebuild may live here. */
        if (host_layout) host_layout->removeWidget(text_animator_item_editor_);
        text_animator_item_editor_->hide();
        text_animator_item_editor_->deleteLater();
        text_animator_item_editor_ = nullptr;
    }
    if (!host_layout)
        return;

    TextAnimator *animator = selected_text_animator();
    TextAnimatorProperty *property = selected_text_animator_property();
    TextSelector *selector = selected_text_animator_selector();
    const bool has_item = property || selector;
    sec_text_animator_item_->setVisible(has_item);
    if (!animator || !has_item)
        return;
    sec_text_animator_item_->setTitle(QString::fromStdString(property ? property->name
                                                                      : selector->name));
    const std::ptrdiff_t item_index = property ? property - animator->properties.data()
                                               : selector - animator->selectors.data();
    const std::ptrdiff_t item_count = property ? (std::ptrdiff_t)animator->properties.size()
                                               : (std::ptrdiff_t)animator->selectors.size();
    btn_text_animator_item_up_->setEnabled(item_index > 0);
    btn_text_animator_item_down_->setEnabled(item_index + 1 < item_count);

    text_animator_item_editor_ = new QWidget(text_animator_item_editor_host_);
    auto *editor = new QVBoxLayout(text_animator_item_editor_);
    editor->setContentsMargins(0, 0, 0, 0);
    editor->setSpacing(6);
    auto *main_host = new QWidget(text_animator_item_editor_);
    QFormLayout *form = fxm_make_inspector_form(main_host);
    editor->addWidget(main_host);
    host_layout->addWidget(text_animator_item_editor_);

    /* Rarely touched selector settings stay folded away. */
    QFormLayout *advanced = nullptr;
    QVBoxLayout *advanced_body = nullptr;
    if (selector) {
        auto *section = new FxmSubsection(fxm_tr("OBSTitles.Advanced"),
                                          QStringLiteral("textanimator.advanced"),
                                          text_animator_item_editor_, false);
        auto *advanced_host = new QWidget(section);
        advanced = fxm_make_inspector_form(advanced_host);
        section->body()->addWidget(advanced_host);
        advanced_body = section->body();
        editor->addWidget(section);
    }
    /* Applies the shared field metrics once the rows exist. */
    struct StyleOnExit {
        QWidget *root;
        ~StyleOnExit() { fxm_apply_transform_panel_widget_style(root); }
    } style_on_exit{text_animator_item_editor_};

    const std::string animator_id = animator->id;
    auto find_animator = [this, animator_id]() -> TextAnimator * {
        if (!layer_) return nullptr;
        auto found = std::find_if(layer_->text_animators.animators.begin(),
                                  layer_->text_animators.animators.end(),
            [&](const TextAnimator &candidate) { return candidate.id == animator_id; });
        return found == layer_->text_animators.animators.end() ? nullptr : &*found;
    };
    auto local_time = [this]() {
        return layer_ ? std::max(0.0, playhead_ - layer_->in_time) : 0.0;
    };
    auto make_spin = [this](double value, double minimum = -100000.0,
                            double maximum = 100000.0, int decimals = 3) {
        auto *spin = new QDoubleSpinBox(text_animator_item_editor_);
        spin->setRange(minimum, maximum);
        spin->setDecimals(decimals);
        spin->setSingleStep(decimals == 0 ? 1.0 : 0.1);
        spin->setValue(value);
        spin->setFixedHeight(24);
        return spin;
    };
    auto add_animated_row = [this, find_animator, local_time, make_spin](
        QFormLayout *target_form, const QString &label, const std::string &item_id,
        bool selector_item, AnimatedProperty TextAnimatorProperty::*property_member,
        AnimatedProperty TextSelector::*selector_member,
        double minimum = -100000.0, double maximum = 100000.0,
        int decimals = 3) {
        TextAnimator *current_animator = find_animator();
        AnimatedProperty *animated = nullptr;
        if (current_animator) {
            if (selector_item) {
                auto found = std::find_if(current_animator->selectors.begin(),
                                          current_animator->selectors.end(),
                    [&](const TextSelector &candidate) { return candidate.id == item_id; });
                if (found != current_animator->selectors.end() && selector_member)
                    animated = &((*found).*selector_member);
            } else {
                auto found = std::find_if(current_animator->properties.begin(),
                                          current_animator->properties.end(),
                    [&](const TextAnimatorProperty &candidate) { return candidate.id == item_id; });
                if (found != current_animator->properties.end() && property_member)
                    animated = &((*found).*property_member);
            }
        }
        if (!animated) return;
        auto *row = new QWidget(text_animator_item_editor_);
        auto *row_layout = new QHBoxLayout(row);
        row_layout->setContentsMargins(0, 0, 0, 0);
        row_layout->setSpacing(4);
        auto *spin = make_spin(animated->evaluate(local_time()), minimum, maximum,
                               decimals);
        auto *key_button = new QPushButton(row);
        key_button->setIcon(fxm_keyframe_diamond_icon(keyframe_at_time(*animated,
                                                                    local_time())));
        fxm_style_keyframe_button(key_button);
        auto resolve = [find_animator, item_id, selector_item,
                        property_member, selector_member]() -> AnimatedProperty * {
            TextAnimator *resolved_animator = find_animator();
            if (!resolved_animator) return nullptr;
            if (selector_item) {
                auto found = std::find_if(resolved_animator->selectors.begin(),
                                          resolved_animator->selectors.end(),
                    [&](const TextSelector &candidate) { return candidate.id == item_id; });
                return found != resolved_animator->selectors.end() && selector_member
                    ? &((*found).*selector_member) : nullptr;
            }
            auto found = std::find_if(resolved_animator->properties.begin(),
                                      resolved_animator->properties.end(),
                [&](const TextAnimatorProperty &candidate) { return candidate.id == item_id; });
            return found != resolved_animator->properties.end() && property_member
                ? &((*found).*property_member) : nullptr;
        };
        auto *navigation = fxm_make_keyframe_controls(
            key_button, row,
            [resolve]() {
                std::vector<double> times;
                if (const AnimatedProperty *target = resolve())
                    for (const Keyframe &key : target->keyframes)
                        times.push_back(key.time);
                return times;
            }, local_time,
            [this](double time) {
                if (layer_)
                    emit keyframe_navigation_requested(layer_->in_time + time);
            });
        row_layout->addWidget(spin, 1);
        row_layout->addWidget(navigation);
        connect(spin, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
                this, [this, spin, resolve, local_time](double value) {
                    if (loading_values_) return;
                    if (AnimatedProperty *target = resolve()) {
                        set_animated_value(*target, local_time(), value);
                        emit live_visual_changed();
                    }
                });
        connect(spin, &QDoubleSpinBox::editingFinished, this, [this]() {
            if (!loading_values_) emit property_changed(true);
        });
        connect(key_button, &QPushButton::clicked, this,
                [this, spin, resolve, local_time]() {
                    if (loading_values_) return;
                    if (AnimatedProperty *target = resolve()) {
                        toggle_keyframe(*target, local_time(), spin->value());
                        rebuild_text_animator_item_editor();
                        emit property_changed(true);
                    }
                });
        key_button->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(key_button, &QPushButton::customContextMenuRequested, this,
                [this, key_button, resolve](const QPoint &position) {
                    AnimatedProperty *target = resolve();
                    if (!target) return;
                    QMenu menu(key_button);
                    QAction *remove_all = menu.addAction(fxm_tr("OBSTitles.DeleteAllKeyframes"));
                    remove_all->setEnabled(!target->keyframes.empty());
                    if (menu.exec(key_button->mapToGlobal(position)) == remove_all &&
                        !target->keyframes.empty()) {
                        target->keyframes.clear();
                        rebuild_text_animator_item_editor();
                        emit property_changed(true);
                    }
                });
        auto *caption = new NumericDragLabel(
            label, row, target_form->parentWidget(),
            [this]() { numeric_label_dragging_ = true; },
            [this]() {
                numeric_label_dragging_ = false;
                if (!loading_values_) emit property_changed(true);
            });
        caption->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        caption->setMinimumWidth(78);
        target_form->addRow(caption, row);
    };

    if (property) {
        const std::string property_id = property->id;
        AnimatedProperty TextAnimatorProperty::*members[] = {
            &TextAnimatorProperty::value, &TextAnimatorProperty::secondary,
            &TextAnimatorProperty::tertiary, &TextAnimatorProperty::quaternary};
        const int components = text_animator_property_component_count(property->type);
        for (int component = 0; component < components; ++component) {
            const bool color = text_animator_property_is_color(property->type);
            add_animated_row(form, text_animator_component_label(property->type, component),
                property_id, false, members[component], nullptr,
                color ? 0.0 : -100000.0, color ? 255.0 : 100000.0,
                color ? 0 : 3);
        }
        return;
    }

    const std::string selector_id = selector->id;
    auto resolve_selector = [find_animator, selector_id]() -> TextSelector * {
        TextAnimator *resolved_animator = find_animator();
        if (!resolved_animator) return nullptr;
        auto found = std::find_if(resolved_animator->selectors.begin(),
                                  resolved_animator->selectors.end(),
            [&](const TextSelector &candidate) { return candidate.id == selector_id; });
        return found == resolved_animator->selectors.end() ? nullptr : &*found;
    };
    auto *name = new QLineEdit(QString::fromStdString(selector->name),
                               text_animator_item_editor_);
    form->addRow(fxm_tr("OBSTitles.Name"), name);
    connect(name, &QLineEdit::editingFinished, this,
            [this, name, resolve_selector]() {
                if (loading_values_) return;
                if (TextSelector *resolved = resolve_selector()) {
                    const std::string value = name->text().trimmed().left(256).toStdString();
                    if (!value.empty() && value != resolved->name) {
                        resolved->name = value;
                        notify_text_animator_changed(true);
                    }
                }
            });
    auto *type_combo = new QComboBox(text_animator_item_editor_);
    for (int i = (int)TextSelectorType::Range; i <= (int)TextSelectorType::Staggered; ++i)
        type_combo->addItem(text_selector_type_label((TextSelectorType)i), i);
    type_combo->setCurrentIndex(type_combo->findData((int)selector->type));
    form->addRow(fxm_tr("OBSTitles.Type"), type_combo);
    connect(type_combo, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this, type_combo, resolve_selector](int) {
                if (loading_values_) return;
                if (TextSelector *resolved = resolve_selector()) {
                    resolved->type = (TextSelectorType)type_combo->currentData().toInt();
                    notify_text_animator_changed(true);
                }
            });
    auto *based_on = new QComboBox(text_animator_item_editor_);
    for (int i = (int)TextAnimatorUnit::Grapheme; i <= (int)TextAnimatorUnit::Sentence; ++i)
        based_on->addItem(text_animator_unit_label((TextAnimatorUnit)i), i);
    based_on->setCurrentIndex(based_on->findData((int)selector->based_on));
    form->addRow(fxm_tr("OBSTitles.BasedOn"), based_on);
    connect(based_on, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this, based_on, resolve_selector](int) {
                if (loading_values_) return;
                if (TextSelector *resolved = resolve_selector()) {
                    resolved->based_on = (TextAnimatorUnit)based_on->currentData().toInt();
                    emit property_changed(true);
                }
            });
    auto *combination = new QComboBox(text_animator_item_editor_);
    for (int i = (int)TextSelectorCombinationMode::Add;
         i <= (int)TextSelectorCombinationMode::Multiply; ++i)
        combination->addItem(text_selector_combination_label((TextSelectorCombinationMode)i), i);
    combination->setCurrentIndex(combination->findData((int)selector->combination));
    advanced->addRow(fxm_tr("OBSTitles.Combine"), combination);
    connect(combination, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this, combination, resolve_selector](int) {
                if (loading_values_) return;
                if (TextSelector *resolved = resolve_selector()) {
                    resolved->combination = (TextSelectorCombinationMode)combination->currentData().toInt();
                    emit property_changed(true);
                }
            });
    auto *direction = new QComboBox(text_animator_item_editor_);
    direction->addItem(fxm_tr("OBSTitles.Forward"), (int)TextSelectorDirection::Forward);
    direction->addItem(fxm_tr("OBSTitles.Reverse"), (int)TextSelectorDirection::Reverse);
    direction->addItem(fxm_tr("OBSTitles.Bidirectional"), (int)TextSelectorDirection::Bidirectional);
    direction->setCurrentIndex(direction->findData((int)selector->direction));
    advanced->addRow(fxm_tr("OBSTitles.Direction"), direction);
    connect(direction, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this, direction, resolve_selector](int) {
                if (loading_values_) return;
                if (TextSelector *resolved = resolve_selector()) {
                    resolved->direction = (TextSelectorDirection)direction->currentData().toInt();
                    emit property_changed(true);
                }
            });
    auto *invert = new FxmSwitch(fxm_tr("OBSTitles.InvertSelection"), text_animator_item_editor_);
    invert->setChecked(selector->invert);
    advanced_body->addWidget(invert);
    connect(invert, &QCheckBox::toggled, this,
            [this, resolve_selector](bool checked) {
                if (loading_values_) return;
                if (TextSelector *resolved = resolve_selector()) {
                    resolved->invert = checked;
                    emit property_changed(true);
                }
            });

    if (selector->type == TextSelectorType::Range) {
        auto *units = new QComboBox(text_animator_item_editor_);
        units->addItem(fxm_tr("OBSTitles.Percentage"), (int)TextRangeUnits::Percentage);
        units->addItem(fxm_tr("OBSTitles.Index"), (int)TextRangeUnits::Index);
        units->setCurrentIndex(units->findData((int)selector->range_units));
        form->addRow(fxm_tr("OBSTitles.Units"), units);
        connect(units, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                [this, units, resolve_selector](int) {
                    if (loading_values_) return;
                    if (TextSelector *resolved = resolve_selector()) {
                        resolved->range_units = (TextRangeUnits)units->currentData().toInt();
                        emit property_changed(true);
                    }
                });
        auto *shape = new QComboBox(text_animator_item_editor_);
        const char *shape_names[] = {"OBSTitles.Square", "OBSTitles.RampUp", "OBSTitles.RampDown", "OBSTitles.Triangle2", "OBSTitles.Round", "OBSTitles.Smooth"};
        for (int i = 0; i <= (int)TextRangeShape::Smooth; ++i)
            shape->addItem(fxm_tr(shape_names[i]), i);
        shape->setCurrentIndex(shape->findData((int)selector->range_shape));
        form->addRow(fxm_tr("OBSTitles.Shape"), shape);
        connect(shape, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                [this, shape, resolve_selector](int) {
                    if (loading_values_) return;
                    if (TextSelector *resolved = resolve_selector()) {
                        resolved->range_shape = (TextRangeShape)shape->currentData().toInt();
                        emit property_changed(true);
                    }
                });
        add_animated_row(form, QStringLiteral("Start"), selector_id, true, nullptr, &TextSelector::start);
        add_animated_row(form, QStringLiteral("End"), selector_id, true, nullptr, &TextSelector::end);
        add_animated_row(form, QStringLiteral("Offset"), selector_id, true, nullptr, &TextSelector::offset);
        add_animated_row(form, QStringLiteral("Amount"), selector_id, true, nullptr, &TextSelector::amount);
        add_animated_row(advanced, fxm_tr("OBSTitles.EaseHigh"), selector_id, true, nullptr, &TextSelector::ease_high, -100.0, 100.0);
        add_animated_row(advanced, fxm_tr("OBSTitles.EaseLow"), selector_id, true, nullptr, &TextSelector::ease_low, -100.0, 100.0);
        add_animated_row(advanced, QStringLiteral("Smoothness"), selector_id, true, nullptr, &TextSelector::smoothness, 0.0, 100.0);
        auto *randomize = new FxmSwitch(fxm_tr("OBSTitles.RandomizeOrder"), text_animator_item_editor_);
        randomize->setChecked(selector->randomize_order);
        auto *seed = new QSpinBox(text_animator_item_editor_);
        seed->setRange(std::numeric_limits<int>::min(), std::numeric_limits<int>::max());
        seed->setValue(selector->random_seed);
        advanced_body->addWidget(randomize);
        advanced->addRow(fxm_tr("OBSTitles.RandomSeed"), seed);
        connect(randomize, &QCheckBox::toggled, this,
                [this, resolve_selector](bool checked) {
                    if (TextSelector *resolved = resolve_selector()) {
                        resolved->randomize_order = checked;
                        emit property_changed(true);
                    }
                });
        connect(seed, QOverload<int>::of(&QSpinBox::valueChanged), this,
                [this, resolve_selector](int value) {
                    if (loading_values_) return;
                    if (TextSelector *resolved = resolve_selector()) {
                        resolved->random_seed = value;
                        emit property_changed(true);
                    }
                });
    } else if (selector->type == TextSelectorType::Staggered) {
        add_animated_row(form, QStringLiteral("Completion"), selector_id, true, nullptr,
                         &TextSelector::completion, 0.0, 100.0);
        add_animated_row(form, QStringLiteral("Stagger"), selector_id, true, nullptr,
                         &TextSelector::stagger_percent, 0.0, 95.0);
        auto *mode = new QComboBox(text_animator_item_editor_);
        mode->addItem(fxm_tr("OBSTitles.Entrance"), (int)TextStaggerMode::Entrance);
        mode->addItem(fxm_tr("OBSTitles.Exit"), (int)TextStaggerMode::Exit);
        mode->setCurrentIndex(mode->findData((int)selector->stagger_mode));
        form->addRow(fxm_tr("OBSTitles.Mode"), mode);
        connect(mode, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                [this, mode, resolve_selector](int) {
                    if (loading_values_) return;
                    if (TextSelector *resolved = resolve_selector()) {
                        resolved->stagger_mode = (TextStaggerMode)mode->currentData().toInt();
                        emit property_changed(true);
                    }
                });
        auto *easing = new QComboBox(text_animator_item_editor_);
        easing->addItem(fxm_tr("OBSTitles.Linear"), (int)EasingType::Linear);
        easing->addItem(fxm_tr("OBSTitles.EaseIn"), (int)EasingType::EaseIn);
        easing->addItem(fxm_tr("OBSTitles.EaseOut"), (int)EasingType::EaseOut);
        easing->addItem(fxm_tr("OBSTitles.EaseInOut2"), (int)EasingType::EaseInOut);
        easing->addItem(fxm_tr("OBSTitles.Bezier"), (int)EasingType::Bezier);
        easing->addItem(fxm_tr("OBSTitles.Hold"), (int)EasingType::Hold);
        easing->setCurrentIndex(easing->findData((int)selector->unit_easing));
        form->addRow(fxm_tr("OBSTitles.UnitEasing"), easing);
        connect(easing, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                [this, easing, resolve_selector](int) {
                    if (loading_values_) return;
                    if (TextSelector *resolved = resolve_selector()) {
                        resolved->unit_easing = (EasingType)easing->currentData().toInt();
                        emit property_changed(true);
                    }
                });
        auto *exclude_spaces = new FxmSwitch(fxm_tr("OBSTitles.ExcludeWhitespace"),
                                             text_animator_item_editor_);
        exclude_spaces->setChecked(selector->exclude_whitespace);
        advanced_body->addWidget(exclude_spaces);
        connect(exclude_spaces, &QCheckBox::toggled, this,
                [this, resolve_selector](bool checked) {
                    if (loading_values_) return;
                    if (TextSelector *resolved = resolve_selector()) {
                        resolved->exclude_whitespace = checked;
                        emit property_changed(true);
                    }
                });
        auto *randomize = new FxmSwitch(fxm_tr("OBSTitles.RandomizeOrder"),
                                        text_animator_item_editor_);
        randomize->setChecked(selector->randomize_order);
        auto *seed = new QSpinBox(text_animator_item_editor_);
        seed->setRange(std::numeric_limits<int>::min(),
                       std::numeric_limits<int>::max());
        seed->setValue(selector->random_seed);
        advanced_body->addWidget(randomize);
        advanced->addRow(fxm_tr("OBSTitles.RandomSeed"), seed);
        connect(randomize, &QCheckBox::toggled, this,
                [this, resolve_selector](bool checked) {
                    if (loading_values_) return;
                    if (TextSelector *resolved = resolve_selector()) {
                        resolved->randomize_order = checked;
                        emit property_changed(true);
                    }
                });
        connect(seed, QOverload<int>::of(&QSpinBox::valueChanged), this,
                [this, resolve_selector](int value) {
                    if (loading_values_) return;
                    if (TextSelector *resolved = resolve_selector()) {
                        resolved->random_seed = value;
                        emit property_changed(true);
                    }
                });
    } else if (selector->type == TextSelectorType::Procedural) {
        auto *mode = new QComboBox(text_animator_item_editor_);
        const char *names[] = {"OBSTitles.Random", "OBSTitles.Noise", "OBSTitles.Wave", "OBSTitles.Sine", "OBSTitles.Sawtooth", "OBSTitles.Pulse", "OBSTitles.Alternating", "OBSTitles.DistanceFromStart", "OBSTitles.DistanceFromEnd", "OBSTitles.DistanceFromCentre", "OBSTitles.DistanceFromCustomIndex"};
        for (int i = 0; i <= (int)TextProceduralMode::DistanceFromCustomIndex; ++i)
            mode->addItem(fxm_tr(names[i]), i);
        mode->setCurrentIndex(mode->findData((int)selector->procedural_mode));
        form->addRow(fxm_tr("OBSTitles.Mode"), mode);
        connect(mode, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                [this, mode, resolve_selector](int) {
                    if (loading_values_) return;
                    if (TextSelector *resolved = resolve_selector()) {
                        resolved->procedural_mode = (TextProceduralMode)mode->currentData().toInt();
                        emit property_changed(true);
                    }
                });
        add_animated_row(form, QStringLiteral("Amplitude"), selector_id, true, nullptr, &TextSelector::amplitude);
        add_animated_row(form, QStringLiteral("Frequency"), selector_id, true, nullptr, &TextSelector::frequency);
        add_animated_row(form, QStringLiteral("Phase"), selector_id, true, nullptr, &TextSelector::phase);
        add_animated_row(form, QStringLiteral("Speed"), selector_id, true, nullptr, &TextSelector::speed);
        add_animated_row(advanced, QStringLiteral("Falloff"), selector_id, true, nullptr, &TextSelector::falloff, 0.0, 1000.0);
        add_animated_row(advanced, QStringLiteral("Minimum"), selector_id, true, nullptr, &TextSelector::minimum);
        add_animated_row(advanced, QStringLiteral("Maximum"), selector_id, true, nullptr, &TextSelector::maximum);
        add_animated_row(advanced, fxm_tr("OBSTitles.CustomIndex"), selector_id, true, nullptr, &TextSelector::custom_index);
    } else if (selector->type == TextSelectorType::TextBased) {
        auto *mode = new QComboBox(text_animator_item_editor_);
        const char *names[] = {"OBSTitles.CharacterRange", "OBSTitles.WordRange", "OBSTitles.LineRange", "OBSTitles.ParagraphRange", "OBSTitles.ExactText", "OBSTitles.RegularExpression", "OBSTitles.Whitespace", "OBSTitles.Numbers", "OBSTitles.Uppercase", "OBSTitles.Lowercase", "OBSTitles.Punctuation", "OBSTitles.RichTextStyleRun", "OBSTitles.ExternalDataRange", "OBSTitles.NewlyAddedText", "OBSTitles.ChangedText"};
        for (int i = 0; i <= (int)TextMatchMode::ChangedText; ++i)
            mode->addItem(fxm_tr(names[i]), i);
        mode->setCurrentIndex(mode->findData((int)selector->match_mode));
        form->addRow(fxm_tr("OBSTitles.Match"), mode);
        auto *match = new QLineEdit(QString::fromStdString(
            selector->match_mode == TextMatchMode::RegularExpression
                ? selector->regular_expression : selector->match_text),
            text_animator_item_editor_);
        const bool uses_pattern = selector->match_mode == TextMatchMode::ExactText ||
            selector->match_mode == TextMatchMode::RegularExpression;
        const bool uses_range = selector->match_mode <= TextMatchMode::ParagraphRange;
        form->addRow(selector->match_mode == TextMatchMode::RegularExpression
                         ? QStringLiteral("Pattern") : QStringLiteral("Text"), match);
        auto *start = new QSpinBox(text_animator_item_editor_);
        auto *end = new QSpinBox(text_animator_item_editor_);
        start->setRange(0, 1000000); end->setRange(0, 1000000);
        start->setValue((int)std::min<size_t>(selector->range_start, 1000000));
        end->setValue((int)std::min<size_t>(selector->range_end, 1000000));
        form->addRow(fxm_tr("OBSTitles.From"), start);
        form->addRow(fxm_tr("OBSTitles.ToBefore"), end);
        auto *case_sensitive = new FxmSwitch(fxm_tr("OBSTitles.CaseSensitive"), text_animator_item_editor_);
        case_sensitive->setChecked(selector->case_sensitive);
        advanced_body->addWidget(case_sensitive);
        auto show_row = [form](QWidget *field, bool visible) {
            field->setVisible(visible);
            if (QWidget *label = form->labelForField(field))
                label->setVisible(visible);
        };
        show_row(match, uses_pattern);
        show_row(start, uses_range);
        show_row(end, uses_range);
        case_sensitive->setEnabled(uses_pattern);
        connect(mode, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                [this, mode, resolve_selector](int) {
                    if (loading_values_) return;
                    if (TextSelector *resolved = resolve_selector()) {
                        resolved->match_mode = (TextMatchMode)mode->currentData().toInt();
                        notify_text_animator_changed(true);
                    }
                });
        connect(match, &QLineEdit::editingFinished, this,
                [this, match, resolve_selector]() {
                    if (TextSelector *resolved = resolve_selector()) {
                        if (resolved->match_mode == TextMatchMode::RegularExpression)
                            resolved->regular_expression = match->text().toStdString();
                        else
                            resolved->match_text = match->text().toStdString();
                        emit property_changed(true);
                    }
                });
        connect(start, QOverload<int>::of(&QSpinBox::valueChanged), this,
                [this, resolve_selector](int value) {
                    if (loading_values_) return;
                    if (TextSelector *resolved = resolve_selector()) {
                        resolved->range_start = (size_t)value;
                        emit property_changed(true);
                    }
                });
        connect(end, QOverload<int>::of(&QSpinBox::valueChanged), this,
                [this, resolve_selector](int value) {
                    if (loading_values_) return;
                    if (TextSelector *resolved = resolve_selector()) {
                        resolved->range_end = (size_t)value;
                        emit property_changed(true);
                    }
                });
        connect(case_sensitive, &QCheckBox::toggled, this,
                [this, resolve_selector](bool checked) {
                    if (TextSelector *resolved = resolve_selector()) {
                        resolved->case_sensitive = checked;
                        emit property_changed(true);
                    }
                });
    } else if (selector->type == TextSelectorType::Wiggly) {
        add_animated_row(form, QStringLiteral("Amount"), selector_id, true, nullptr, &TextSelector::wiggly_amount);
        add_animated_row(form, QStringLiteral("Frequency"), selector_id, true, nullptr, &TextSelector::wiggly_frequency);
        add_animated_row(form, QStringLiteral("Correlation"), selector_id, true, nullptr, &TextSelector::correlation, 0.0, 100.0);
        add_animated_row(advanced, fxm_tr("OBSTitles.TemporalPhase"), selector_id, true, nullptr, &TextSelector::temporal_phase);
        add_animated_row(advanced, fxm_tr("OBSTitles.SpatialPhase"), selector_id, true, nullptr, &TextSelector::spatial_phase);
        add_animated_row(advanced, QStringLiteral("Minimum"), selector_id, true, nullptr, &TextSelector::minimum_influence);
        add_animated_row(advanced, QStringLiteral("Maximum"), selector_id, true, nullptr, &TextSelector::maximum_influence);
        auto *seed = new QSpinBox(text_animator_item_editor_);
        seed->setRange(std::numeric_limits<int>::min(), std::numeric_limits<int>::max());
        seed->setValue(selector->wiggly_seed);
        auto *lock = new FxmSwitch(fxm_tr("OBSTitles.LockDimensions"), text_animator_item_editor_);
        lock->setChecked(selector->lock_dimensions);
        auto *per_character = new FxmSwitch(fxm_tr("OBSTitles.RandomPerCharacter"), text_animator_item_editor_);
        per_character->setChecked(selector->per_character_random);
        advanced->addRow(fxm_tr("OBSTitles.RandomSeed"), seed);
        advanced_body->addWidget(lock);
        advanced_body->addWidget(per_character);
        connect(seed, QOverload<int>::of(&QSpinBox::valueChanged), this,
                [this, resolve_selector](int value) {
                    if (loading_values_) return;
                    if (TextSelector *resolved = resolve_selector()) {
                        resolved->wiggly_seed = value;
                        emit property_changed(true);
                    }
                });
        connect(lock, &QCheckBox::toggled, this,
                [this, resolve_selector](bool checked) {
                    if (TextSelector *resolved = resolve_selector()) {
                        resolved->lock_dimensions = checked;
                        emit property_changed(true);
                    }
                });
        connect(per_character, &QCheckBox::toggled, this,
                [this, resolve_selector](bool checked) {
                    if (TextSelector *resolved = resolve_selector()) {
                        resolved->per_character_random = checked;
                        emit property_changed(true);
                    }
                });
    }
    for (QComboBox *combo : text_animator_item_editor_->findChildren<QComboBox *>()) {
        combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        combo->setMinimumContentsLength(4);
    }
}
