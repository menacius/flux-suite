#pragma once

#include "obs-dock-style.h"
#include "title-localization.h"
#include "title-variables-settings.h"

#include <QAbstractItemView>
#include <QButtonGroup>
#include <QClipboard>
#include <QColor>
#include <QColorDialog>
#include <QFileInfo>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QShortcut>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QTableWidget>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cstdio>
#include <functional>
#include <set>
#include "fxm-theme-style.h"

/* Editor for the title variables of the current scene collection and the global
 * ones. It works on a copy: nothing changes until the dialog is accepted, after
 * which the owner stores variables(). No Q_OBJECT, so it stays header-only. */
class VariablesDialog : public QDialog {
public:
    using Variable = fxm::variables::Variable;
    using Scope = fxm::variables::Scope;
    using Type = fxm::variables::Type;
    using IconProvider = std::function<QIcon(const char *)>;
    enum class Filter { All, Collection, Global };
    enum Column { NameColumn, TypeColumn, ValueColumn, SourceColumn, OnAirColumn, ScopeColumn, ColumnCount };
    using Link = fxm::variables::Link;
    using OnAir = fxm::variables::OnAir;

    /* What a variable can be linked to, as currently known to the owner. */
    struct LinkTable {
        std::string path;
        std::vector<std::string> columns;
    };
    struct LinkSource {
        std::string id;
        QString name;
        std::vector<std::pair<std::string, QString>> fields; /* path, sample */
        std::vector<LinkTable> tables;
    };

    VariablesDialog(const std::vector<Variable> &variables, const QString &collection_name,
                    IconProvider icons = {}, QWidget *parent = nullptr)
        : QDialog(parent), rows_(variables), icons_(std::move(icons))
    {
        setObjectName(QStringLiteral("FxmVariablesDialog"));
        setWindowTitle(fxm_tr("OBSTitles.Variables"));
        resize(1040, 560);
        setMinimumSize(760, 400);

        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(16, 14, 16, 14);
        layout->setSpacing(10);

        auto *heading = new QLabel(fxm_tr("OBSTitles.Variables"), this);
        heading->setObjectName(QStringLiteral("FxmVariablesHeading"));
        layout->addWidget(heading);
        auto *hint = new QLabel(
            QStringLiteral("Write {!NAME!} in any Live Text Cue. Variables of this scene "
                           "collection override global variables with the same name."),
            this);
        hint->setObjectName(QStringLiteral("FxmVariablesHint"));
        hint->setWordWrap(true);
        layout->addWidget(hint);

        auto *filter_row = new QHBoxLayout();
        filter_row->setSpacing(4);
        filters_ = new QButtonGroup(this);
        QString collection_caption = collection_name.isEmpty()
            ? fxm_tr("OBSTitles.ThisCollection") : collection_name;
        const QString collection_tip =
            fxm_tr("OBSTitles.VariablesSavedWithTheSceneCollection")
                .arg(collection_caption);
        if (collection_caption.size() > 28)
            collection_caption = collection_caption.left(27) + QChar(0x2026);
        const QString captions[] = {QStringLiteral("All"), collection_caption,
                                    QStringLiteral("Global")};
        const QString tips[] = {fxm_tr("OBSTitles.EveryVariable"), collection_tip,
                                fxm_tr("OBSTitles.VariablesSharedByAllSceneCollections")};
        const char *filter_icons[] = {nullptr, "folder.svg", "globe.svg"};
        for (int id = 0; id < 3; ++id) {
            filter_captions_[id] = captions[id];
            filter_captions_[id].replace(QLatin1Char('&'), QStringLiteral("&&"));
            auto *button = tool_button(filter_icons[id], captions[id], tips[id]);
            button->setCheckable(true);
            button->setProperty("fxmPill", true);
            filters_->addButton(button, id);
            filter_row->addWidget(button);
            filter_buttons_[id] = button;
        }
        filter_buttons_[0]->setChecked(true);
        filter_row->addStretch(1);
        search_ = new QLineEdit(this);
        search_->setPlaceholderText(fxm_tr("OBSTitles.SearchNameOrValuePlaceholder"));
        search_->setClearButtonEnabled(true);
        search_->setMinimumWidth(200);
        filter_row->addWidget(search_);
        layout->addLayout(filter_row);

        auto *actions = new QHBoxLayout();
        actions->setSpacing(6);
        auto *add = tool_button("add.svg", fxm_tr("OBSTitles.NewVariable3"),
                                fxm_tr("OBSTitles.AddAVariableCtrlN"));
        duplicate_ = tool_button("duplicate.svg", QStringLiteral("Duplicate"),
                                 fxm_tr("OBSTitles.DuplicateTheSelectedVariables"));
        move_ = tool_button("swap.svg", fxm_tr("OBSTitles.ChangeScope"),
                            QStringLiteral("Move the selected variables between this scene "
                                           "collection and global"));
        remove_ = tool_button("delete.svg", QStringLiteral("Delete"),
                              fxm_tr("OBSTitles.DeleteTheSelectedVariablesDel"));
        auto *import_button = tool_button("import.svg", QStringLiteral("Import"),
                                          fxm_tr("OBSTitles.ImportVariablesFromAFile"));
        auto *export_button = tool_button("export.svg", QStringLiteral("Export"),
                                          fxm_tr("OBSTitles.ExportVariablesToAFile"));
        actions->addWidget(add);
        actions->addWidget(duplicate_);
        actions->addWidget(move_);
        actions->addWidget(remove_);
        actions->addStretch(1);
        actions->addWidget(import_button);
        actions->addWidget(export_button);
        layout->addLayout(actions);

        auto *move_menu = new QMenu(move_);
        add_scope_actions(*move_menu);
        move_->setMenu(move_menu);
        move_->setPopupMode(QToolButton::InstantPopup);

        auto *export_menu = new QMenu(export_button);
        export_menu->addAction(fxm_tr("OBSTitles.AllVariables"), this,
                               [this]() { export_to_file(Filter::All, false); });
        export_menu->addAction(fxm_tr("OBSTitles.ThisSceneCollection2"), this,
                               [this]() { export_to_file(Filter::Collection, false); });
        export_menu->addAction(fxm_tr("OBSTitles.GlobalVariables"), this,
                               [this]() { export_to_file(Filter::Global, false); });
        QAction *export_selected = export_menu->addAction(
            fxm_tr("OBSTitles.SelectedVariables"), this,
            [this]() { export_to_file(Filter::All, true); });
        connect(export_menu, &QMenu::aboutToShow, this, [this, export_selected]() {
            export_selected->setEnabled(!selected_indexes().empty());
        });
        export_button->setMenu(export_menu);
        export_button->setPopupMode(QToolButton::InstantPopup);

        pages_ = new QStackedWidget(this);
        table_ = new QTableWidget(0, ColumnCount, pages_);
        table_->setHorizontalHeaderLabels({fxm_tr("OBSTitles.Name"), fxm_tr("OBSTitles.Type"),
                                           QStringLiteral("Value"),
                                           QStringLiteral("Source"), fxm_tr("OBSTitles.OnAir"),
                                           QStringLiteral("Scope")});
        table_->horizontalHeader()->setSectionResizeMode(SourceColumn, QHeaderView::Interactive);
        table_->horizontalHeader()->setSectionResizeMode(OnAirColumn, QHeaderView::Fixed);
        table_->horizontalHeader()->setSectionResizeMode(NameColumn, QHeaderView::Interactive);
        table_->horizontalHeader()->setSectionResizeMode(ValueColumn, QHeaderView::Stretch);
        table_->horizontalHeader()->setSectionResizeMode(ScopeColumn, QHeaderView::Fixed);
        table_->horizontalHeader()->setHighlightSections(false);
        table_->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        table_->horizontalHeader()->setSectionResizeMode(TypeColumn, QHeaderView::Fixed);
        table_->setColumnWidth(TypeColumn, 120);
        table_->setColumnWidth(NameColumn, 170);
        table_->setColumnWidth(SourceColumn, 220);
        table_->setColumnWidth(OnAirColumn, 190);
        table_->setColumnWidth(ScopeColumn, 150);
        table_->verticalHeader()->setVisible(false);
        table_->verticalHeader()->setDefaultSectionSize(38);
        table_->setShowGrid(false);
        table_->setAlternatingRowColors(true);
        table_->setSelectionBehavior(QAbstractItemView::SelectRows);
        table_->setSelectionMode(QAbstractItemView::ExtendedSelection);
        table_->setContextMenuPolicy(Qt::CustomContextMenu);
        pages_->addWidget(table_);
        empty_ = new QLabel(pages_);
        empty_->setObjectName(QStringLiteral("FxmVariablesEmpty"));
        empty_->setAlignment(Qt::AlignCenter);
        empty_->setWordWrap(true);
        pages_->addWidget(empty_);
        layout->addWidget(pages_, 1);

        auto *on_air_row = new QHBoxLayout();
        on_air_row->addWidget(new QLabel(
            fxm_tr("OBSTitles.WhenAVariableChangesWhileItsTitle"), this));
        default_on_air_ = new QComboBox(this);
        for (const OnAir mode : {OnAir::Manual, OnAir::Recue, OnAir::Immediate})
            default_on_air_->addItem(on_air_label(mode), static_cast<int>(mode));
        default_on_air_->setToolTip(QStringLiteral(
            "Applies to every variable whose On air setting is Default"));
        on_air_row->addWidget(default_on_air_);
        on_air_row->addStretch(1);
        layout->addLayout(on_air_row);
        connect(default_on_air_, qOverload<int>(&QComboBox::activated), this,
                [this](int) { rebuild(); });

        auto *footer = new QHBoxLayout();
        status_ = new QLabel(this);
        status_->setWordWrap(true);
        footer->addWidget(status_, 1);
        auto *box = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, this);
        save_ = box->button(QDialogButtonBox::Save);
        footer->addWidget(box);
        layout->addLayout(footer);
        /* Enter confirms a cell or the search field, never the whole window. */
        for (QAbstractButton *button : box->buttons()) {
            if (auto *push = qobject_cast<QPushButton *>(button)) {
                push->setAutoDefault(false);
                push->setDefault(false);
            }
        }

        fxm::ui::ObsThemedStyle::install(this, [](const QString &selector) {
            QString style = QStringLiteral(
                "$ QLabel#FxmVariablesHeading{font-size:17px;font-weight:bold;}"
                "$ QLabel#FxmVariablesHint{color:palette(placeholder-text);}"
                "$ QLabel#FxmVariablesEmpty{color:palette(placeholder-text);"
                "border:1px dashed %1;border-radius:6px;padding:24px;}"
                "$ QToolButton{border:1px solid %1;border-radius:6px;padding:5px 10px;"
                "background:palette(button);color:palette(button-text);}"
                "$ QToolButton:hover{border-color:%2;}"
                "$ QToolButton:disabled{color:palette(mid);background:transparent;}"
                "$ QToolButton::menu-indicator{image:none;width:0px;}"
                "$ QToolButton[fxmPill=\"true\"]{border-radius:13px;padding:4px 12px;"
                "background:transparent;color:palette(text);}"
                "$ QToolButton[fxmPill=\"true\"]:checked{background:palette(highlight);"
                "color:palette(highlighted-text);border-color:palette(highlight);}"
                "$ QLineEdit{border:1px solid %1;border-radius:6px;padding:5px 8px;}"
                "$ QLineEdit:focus{border-color:palette(highlight);}"
                "$ QTableWidget{border:1px solid %1;border-radius:6px;outline:0;}"
                "$ QTableWidget QLineEdit{border-radius:0;padding:0 4px;}"
                "$ QHeaderView::section{background:transparent;border:none;"
                "border-bottom:1px solid %1;padding:7px 6px;font-weight:bold;}"
                "$ QTableWidget QComboBox{margin:5px 8px;padding:1px 8px;}"
                "$ QTableWidget QToolButton{margin:5px 8px;padding:1px 8px;}");
            style.replace(QLatin1Char('$'), selector);
            return style.arg(fxm::ui::obs_border_color().name(),
                             fxm::ui::obs_hover_border_color().name());
        });

        connect(box, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
        connect(filters_, &QButtonGroup::idClicked, this, [this](int) { rebuild(); });
        connect(search_, &QLineEdit::textChanged, this, [this]() { rebuild(); });
        connect(add, &QToolButton::clicked, this, [this]() { add_variable(); });
        connect(duplicate_, &QToolButton::clicked, this, [this]() { duplicate_selected(); });
        connect(remove_, &QToolButton::clicked, this, [this]() { remove_selected(); });
        connect(import_button, &QToolButton::clicked, this, [this]() { import_from_file(); });
        connect(table_, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *item) {
            const int index = row_index(item->row());
            if (index < 0)
                return;
            if (item->column() == NameColumn)
                rows_[index].name = item->text().toStdString();
            else if (item->column() == ValueColumn && rows_[index].type == Type::Text)
                rows_[index].value = item->text().toStdString();
            refresh_state();
        });
        /* Image, colour and sound values are picked, not typed. */
        connect(table_, &QTableWidget::cellDoubleClicked, this, [this](int row, int column) {
            const int index = row_index(row);
            if (index < 0 || column != ValueColumn || rows_[index].type == Type::Text)
                return;
            pick_value(index);
        });
        connect(table_, &QTableWidget::itemSelectionChanged, this,
                [this]() { update_actions(); });
        connect(table_, &QWidget::customContextMenuRequested, this,
                [this](const QPoint &point) { show_context_menu(point); });
        auto *new_shortcut = new QShortcut(QKeySequence(QKeySequence::New), this);
        connect(new_shortcut, &QShortcut::activated, this, [this]() { add_variable(); });
        auto *delete_shortcut = new QShortcut(QKeySequence(QKeySequence::Delete), table_);
        delete_shortcut->setContext(Qt::WidgetShortcut);
        connect(delete_shortcut, &QShortcut::activated, this, [this]() { remove_selected(); });

        rebuild();
    }

    /* The edited tables. Rows left completely blank are dropped. */
    std::vector<Variable> variables() const
    {
        std::vector<Variable> result;
        for (const Variable &row : rows_) {
            if (blank(row))
                continue;
            Variable item = row;
            item.name = fxm::variables::trim(item.name);
            result.push_back(std::move(item));
        }
        return result;
    }

    void set_link_sources(std::vector<LinkSource> sources)
    {
        sources_ = std::move(sources);
        rebuild();
    }

    void set_default_on_air(OnAir mode)
    {
        default_on_air_->setCurrentIndex(
            std::max(0, default_on_air_->findData(static_cast<int>(mode))));
        rebuild();
    }

    OnAir default_on_air() const
    {
        return static_cast<OnAir>(default_on_air_->currentData().toInt());
    }

    void set_link(int index, const Link &link)
    {
        if (index < 0 || index >= static_cast<int>(rows_.size()))
            return;
        rows_[index].link = link;
        rows_[index].has_resolved = false;
        rows_[index].resolved.clear();
        rebuild();
    }

    bool can_save() const { return save_->isEnabled(); }
    QTableWidget *table() const { return table_; }
    void set_search(const QString &text) { search_->setText(text); }
    void set_filter(Filter filter) { filter_buttons_[static_cast<int>(filter)]->click(); }

    /* A new row goes to the shown scope; under "All", to the scene collection. */
    void add_variable()
    {
        search_->clear();
        const Scope scope = filter() == Filter::Global ? Scope::Global : Scope::Collection;
        rows_.push_back({std::string(), std::string(), scope});
        rebuild();
        const int row = table_row(static_cast<int>(rows_.size()) - 1);
        if (row >= 0) {
            table_->setCurrentCell(row, NameColumn);
            table_->editItem(table_->item(row, NameColumn));
        }
    }

    void remove_selected()
    {
        const std::vector<int> indexes = selected_indexes();
        for (auto it = indexes.rbegin(); it != indexes.rend(); ++it)
            rows_.erase(rows_.begin() + *it);
        if (!indexes.empty())
            rebuild();
    }

    void duplicate_selected()
    {
        std::vector<int> copies;
        for (const int index : selected_indexes()) {
            Variable copy = rows_[index];
            const std::string base = fxm::variables::trim(copy.name);
            for (int number = 2; !base.empty(); ++number) {
                copy.name = base + " " + std::to_string(number);
                if (!name_used(copy.name, copy.scope))
                    break;
            }
            rows_.push_back(std::move(copy));
            copies.push_back(static_cast<int>(rows_.size()) - 1);
        }
        if (copies.empty())
            return;
        rebuild();
        select_indexes(copies);
    }

    void set_selected_scope(Scope scope)
    {
        const std::vector<int> indexes = selected_indexes();
        if (indexes.empty())
            return;
        for (const int index : indexes)
            rows_[index].scope = scope;
        rebuild();
        select_indexes(indexes);
    }

    QByteArray export_data(Filter which, bool selected_only = false) const
    {
        const std::vector<int> selection = selected_indexes();
        std::vector<Variable> chosen;
        for (int index = 0; index < static_cast<int>(rows_.size()); ++index) {
            Variable row = rows_[index];
            row.name = fxm::variables::trim(row.name);
            if (!fxm::variables::valid_name(row.name) || !in_scope(row, which))
                continue;
            if (selected_only &&
                std::find(selection.begin(), selection.end(), index) == selection.end())
                continue;
            chosen.push_back(std::move(row));
        }
        return fxm::variables::to_document(chosen);
    }

    fxm::variables::MergeResult import_variables(const std::vector<Variable> &incoming,
                                                 bool replace_existing,
                                                 std::optional<Scope> force_scope = std::nullopt)
    {
        const auto result =
            fxm::variables::merge(rows_, incoming, replace_existing, force_scope);
        search_->clear();
        filter_buttons_[0]->setChecked(true);
        rebuild();
        return result;
    }

private:
    static bool blank(const Variable &row)
    {
        return fxm::variables::trim(row.name).empty() && row.value.empty() &&
               !row.link.active();
    }

    static QString on_air_label(OnAir mode)
    {
        switch (mode) {
        case OnAir::Recue: return fxm_tr("OBSTitles.AutoUncueU2192Cue");
        case OnAir::Immediate: return fxm_tr("OBSTitles.ChangeImmediately");
        default: return fxm_tr("OBSTitles.ManualNextCue");
        }
    }

    const LinkSource *link_source(const std::string &id) const
    {
        for (const LinkSource &source : sources_) {
            if (source.id == id)
                return &source;
        }
        return nullptr;
    }

    QString link_summary(const Link &link) const
    {
        if (!link.active())
            return fxm_tr("OBSTitles.FixedValue2");
        const LinkSource *source = link_source(link.source_id);
        QString text = (source ? source->name : fxm_tr("OBSTitles.MissingSource2")) +
                       QStringLiteral(" \u00b7 ") + QString::fromStdString(link.field_path);
        if (link.by_row())
            text += QStringLiteral("  [row: %1]").arg(QString::fromStdString(link.row_variable));
        return text;
    }

    /* Chooses where one variable reads its value. */
    void edit_link(int index)
    {
        if (index < 0 || index >= static_cast<int>(rows_.size()))
            return;
        const Link current = rows_[index].link;
        QDialog dialog(this);
        dialog.setWindowTitle(fxm_tr("OBSTitles.VariableSource"));
        auto *layout = new QVBoxLayout(&dialog);
        auto *form = new QFormLayout();
        auto *source = new QComboBox(&dialog);
        source->addItem(fxm_tr("OBSTitles.FixedValue"), QString());
        for (const LinkSource &item : sources_)
            source->addItem(item.name, QString::fromStdString(item.id));
        if (current.active() && !link_source(current.source_id))
            source->addItem(fxm_tr("OBSTitles.MissingSource"),
                            QString::fromStdString(current.source_id));
        source->setCurrentIndex(std::max(
            0, source->findData(QString::fromStdString(current.source_id))));
        auto *mode = new QComboBox(&dialog);
        mode->addItem(fxm_tr("OBSTitles.OneFieldOfTheSource"));
        mode->addItem(fxm_tr("OBSTitles.ATableColumnRowChosenByA"));
        mode->setCurrentIndex(current.by_row() ? 1 : 0);
        auto *table = new QComboBox(&dialog);
        auto *field = new QComboBox(&dialog);
        field->setEditable(true);
        auto *selector = new QComboBox(&dialog);
        for (int other = 0; other < static_cast<int>(rows_.size()); ++other) {
            const std::string name = fxm::variables::trim(rows_[other].name);
            if (other != index && !name.empty() && !rows_[other].link.by_row())
                selector->addItem(QString::fromStdString(name));
        }
        selector->setCurrentIndex(std::max(
            0, selector->findText(QString::fromStdString(current.row_variable))));
        auto *key = new QComboBox(&dialog);
        form->addRow(fxm_tr("OBSTitles.ValueFrom"), source);
        form->addRow(fxm_tr("OBSTitles.Read"), mode);
        form->addRow(fxm_tr("OBSTitles.ChartTable"), table);
        form->addRow(fxm_tr("OBSTitles.Field"), field);
        form->addRow(fxm_tr("OBSTitles.RowVariable"), selector);
        form->addRow(fxm_tr("OBSTitles.ItsValueMatches"), key);
        layout->addLayout(form);
        auto *hint = new QLabel(QStringLiteral(
            "The Value column stays as the fallback while the source has no data."), &dialog);
        hint->setWordWrap(true);
        layout->addWidget(hint);
        auto *box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel,
                                         &dialog);
        layout->addWidget(box);
        connect(box, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        connect(box, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

        auto selected_source = [this, source]() {
            return link_source(source->currentData().toString().toStdString());
        };
        auto fill_columns = [selected_source, mode, table, field, key, current]() {
            const LinkSource *item = selected_source();
            const QString wanted = field->currentText().isEmpty()
                ? QString::fromStdString(current.field_path) : field->currentData().toString();
            field->clear();
            key->clear();
            key->addItem(fxm_tr("OBSTitles.RowNumber123"), QString());
            if (item && mode->currentIndex() == 0) {
                for (const auto &entry : item->fields) {
                    const QString path = QString::fromStdString(entry.first);
                    field->addItem(entry.second.isEmpty()
                        ? path : QStringLiteral("%1   (%2)").arg(path, entry.second), path);
                }
            } else if (item) {
                for (const LinkTable &candidate : item->tables) {
                    if (candidate.path != table->currentData().toString().toStdString())
                        continue;
                    for (const std::string &column : candidate.columns) {
                        const QString name = QString::fromStdString(column);
                        field->addItem(name, name);
                        key->addItem(name, name);
                    }
                }
            }
            const int found = field->findData(wanted);
            if (found >= 0)
                field->setCurrentIndex(found);
            else if (!wanted.isEmpty()) {
                field->addItem(wanted, wanted);
                field->setCurrentIndex(field->count() - 1);
            }
            key->setCurrentIndex(std::max(
                0, key->findData(QString::fromStdString(current.key_column))));
        };
        auto fill_tables = [selected_source, table, current, fill_columns]() {
            {
                const QSignalBlocker blocker(table);
                table->clear();
                if (const LinkSource *item = selected_source()) {
                    for (const LinkTable &candidate : item->tables)
                        table->addItem(QString::fromStdString(candidate.path),
                                       QString::fromStdString(candidate.path));
                }
                table->setCurrentIndex(std::max(
                    0, table->findData(QString::fromStdString(current.table_path))));
            }
            fill_columns();
        };
        auto show_rows = [source, mode, table, field, selector, key, form]() {
            const bool linked = !source->currentData().toString().isEmpty();
            const bool by_row = linked && mode->currentIndex() == 1;
            auto show = [form](QWidget *widget, bool visible) {
                widget->setVisible(visible);
                if (QWidget *label = form->labelForField(widget))
                    label->setVisible(visible);
            };
            show(mode, linked);
            show(field, linked);
            show(table, by_row && table->count() > 1);
            show(selector, by_row);
            show(key, by_row);
        };
        connect(source, qOverload<int>(&QComboBox::currentIndexChanged), &dialog,
                [fill_tables, show_rows](int) { fill_tables(); show_rows(); });
        connect(mode, qOverload<int>(&QComboBox::currentIndexChanged), &dialog,
                [fill_columns, show_rows](int) { fill_columns(); show_rows(); });
        connect(table, qOverload<int>(&QComboBox::currentIndexChanged), &dialog,
                [fill_columns](int) { fill_columns(); });
        fill_tables();
        show_rows();
        dialog.resize(460, dialog.sizeHint().height());
        if (dialog.exec() != QDialog::Accepted)
            return;

        Link next;
        next.source_id = source->currentData().toString().toStdString();
        if (!next.source_id.empty()) {
            const int found = field->findText(field->currentText());
            next.field_path = (found >= 0 ? field->itemData(found).toString()
                                          : field->currentText().trimmed()).toStdString();
            if (mode->currentIndex() == 1) {
                next.row_variable = selector->currentText().toStdString();
                next.table_path = table->currentData().toString().toStdString();
                next.key_column = key->currentData().toString().toStdString();
            }
        }
        if (!next.active())
            next = Link();
        if (next != current)
            set_link(index, next);
    }

    static bool in_scope(const Variable &row, Filter which)
    {
        return which == Filter::All ||
               (which == Filter::Global) == (row.scope == Scope::Global);
    }

    QIcon icon(const char *file_name) const
    {
        return icons_ && file_name ? icons_(file_name) : QIcon();
    }

    QToolButton *tool_button(const char *file_name, const QString &text, const QString &tip)
    {
        auto *button = new QToolButton(this);
        QString caption = text;
        button->setText(caption.replace(QLatin1Char('&'), QStringLiteral("&&")));
        button->setIcon(icon(file_name));
        button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        button->setToolTip(tip);
        button->setCursor(Qt::PointingHandCursor);
        return button;
    }

    void add_link_widgets(int row, int index)
    {
        const Variable &variable = rows_[index];
        for (const int column : {SourceColumn, OnAirColumn}) {
            auto *item = new QTableWidgetItem();
            item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
            table_->setItem(row, column, item);
        }
        auto *source = new QToolButton(table_);
        QString summary = link_summary(variable.link);
        source->setText(summary.replace(QLatin1Char('&'), QStringLiteral("&&")));
        source->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        source->setToolTip(variable.link.active()
            ? fxm_tr("OBSTitles.CurrentValue2")
                  .arg(QString::fromStdString(variable.current()))
            : fxm_tr("OBSTitles.LinkThisVariableToADataSource"));
        source->setCursor(Qt::PointingHandCursor);
        connect(source, &QToolButton::clicked, this, [this, index]() {
            /* The button is destroyed by the rebuild that follows an edit. */
            QMetaObject::invokeMethod(this, [this, index]() { edit_link(index); },
                                      Qt::QueuedConnection);
        });
        table_->setCellWidget(row, SourceColumn, source);

        auto *on_air = new QComboBox(table_);
        on_air->addItem(fxm_tr("OBSTitles.Default"), static_cast<int>(OnAir::Default));
        for (const OnAir mode : {OnAir::Manual, OnAir::Recue, OnAir::Immediate})
            on_air->addItem(on_air_label(mode), static_cast<int>(mode));
        on_air->setCurrentIndex(on_air->findData(static_cast<int>(variable.on_air)));
        on_air->setToolTip(fxm_tr("OBSTitles.DefaultTooltip").arg(on_air_label(default_on_air())));
        on_air->setFocusPolicy(Qt::TabFocus);
        connect(on_air, qOverload<int>(&QComboBox::activated), this,
                [this, index, on_air](int) {
            rows_[index].on_air = static_cast<OnAir>(on_air->currentData().toInt());
        });
        table_->setCellWidget(row, OnAirColumn, on_air);
    }

    void add_scope_actions(QMenu &menu)
    {
        menu.addAction(icon("folder.svg"), fxm_tr("OBSTitles.MoveToThisSceneCollection"),
                       this, [this]() { set_selected_scope(Scope::Collection); });
        menu.addAction(icon("globe.svg"), fxm_tr("OBSTitles.MakeGlobal"),
                       this, [this]() { set_selected_scope(Scope::Global); });
    }

    Filter filter() const { return static_cast<Filter>(filters_->checkedId()); }

    int row_index(int table_row) const
    {
        const QTableWidgetItem *item = table_->item(table_row, NameColumn);
        return item ? item->data(Qt::UserRole).toInt() : -1;
    }

    int table_row(int index) const
    {
        for (int row = 0; row < table_->rowCount(); ++row) {
            if (row_index(row) == index)
                return row;
        }
        return -1;
    }

    std::vector<int> selected_indexes() const
    {
        std::set<int> indexes;
        for (const QModelIndex &selected : table_->selectionModel()->selectedIndexes()) {
            const int index = row_index(selected.row());
            if (index >= 0)
                indexes.insert(index);
        }
        return {indexes.begin(), indexes.end()};
    }

    void select_indexes(const std::vector<int> &indexes)
    {
        QItemSelection selection;
        for (const int index : indexes) {
            const int row = table_row(index);
            if (row >= 0)
                selection.select(table_->model()->index(row, NameColumn),
                                 table_->model()->index(row, ScopeColumn));
        }
        table_->selectionModel()->select(selection, QItemSelectionModel::ClearAndSelect);
    }

    bool name_used(const std::string &name, Scope scope) const
    {
        return std::any_of(rows_.begin(), rows_.end(), [&](const Variable &row) {
            return row.scope == scope &&
                   fxm::variables::names_equal(fxm::variables::trim(row.name), name);
        });
    }

    void rebuild()
    {
        const QString needle = search_->text().trimmed();
        {
            const QSignalBlocker blocker(table_);
            table_->clearSelection();
            table_->setRowCount(0);
            for (int index = 0; index < static_cast<int>(rows_.size()); ++index) {
                const Variable &variable = rows_[index];
                const QString name = QString::fromStdString(variable.name);
                const QString value = QString::fromStdString(variable.value);
                if (!in_scope(variable, filter()))
                    continue;
                if (!needle.isEmpty() && !name.contains(needle, Qt::CaseInsensitive) &&
                    !value.contains(needle, Qt::CaseInsensitive))
                    continue;
                const int row = table_->rowCount();
                table_->insertRow(row);
                auto *name_item = new QTableWidgetItem(name);
                name_item->setData(Qt::UserRole, index);
                table_->setItem(row, NameColumn, name_item);
                auto *value_item = new QTableWidgetItem(value);
                if (variable.type != Type::Text) {
                    value_item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
                    if (variable.type == Type::Color) {
                        uint32_t argb = 0;
                        if (fxm::variables::parse_color_text(variable.value, &argb)) {
                            const QColor swatch = QColor::fromRgba(argb);
                            value_item->setBackground(swatch);
                            value_item->setForeground(swatch.lightness() > 140 ? Qt::black
                                                                                : Qt::white);
                        }
                    } else if (!variable.value.empty()) {
                        value_item->setText(QFileInfo(value).fileName());
                    }
                    value_item->setToolTip(value);
                }
                table_->setItem(row, ValueColumn, value_item);
                auto *type_item = new QTableWidgetItem();
                type_item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
                table_->setItem(row, TypeColumn, type_item);
                auto *type = new QComboBox(table_);
                for (const char *label : {"Text", "Image", "Color", "Sound"})
                    type->addItem(QString::fromLatin1(label));
                type->setCurrentIndex(static_cast<int>(variable.type));
                type->setFocusPolicy(Qt::TabFocus);
                connect(type, qOverload<int>(&QComboBox::activated), this,
                        [this, index](int choice) {
                    const Type next = static_cast<Type>(choice);
                    if (rows_[index].type != next) {
                        rows_[index].type = next;
                        /* A value of another kind is meaningless. */
                        if (next == Type::Color &&
                            !fxm::variables::parse_color_text(rows_[index].value))
                            rows_[index].value.clear();
                        else if ((next == Type::Image || next == Type::Sound) &&
                                 !QFileInfo::exists(QString::fromStdString(rows_[index].value)))
                            rows_[index].value.clear();
                    }
                    QMetaObject::invokeMethod(this, [this]() { rebuild(); },
                                              Qt::QueuedConnection);
                });
                table_->setCellWidget(row, TypeColumn, type);
                add_link_widgets(row, index);
                auto *scope_item = new QTableWidgetItem();
                scope_item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
                table_->setItem(row, ScopeColumn, scope_item);
                auto *scope = new QComboBox(table_);
                scope->addItem(icon("folder.svg"), fxm_tr("OBSTitles.Collection"));
                scope->addItem(icon("globe.svg"), fxm_tr("OBSTitles.Global"));
                scope->setCurrentIndex(variable.scope == Scope::Global ? 1 : 0);
                scope->setFocusPolicy(Qt::TabFocus);
                connect(scope, qOverload<int>(&QComboBox::activated), this,
                        [this, index](int choice) {
                    rows_[index].scope = choice == 1 ? Scope::Global : Scope::Collection;
                    /* The combo that emitted this is destroyed by a rebuild. */
                    QMetaObject::invokeMethod(this, [this]() { rebuild(); },
                                              Qt::QueuedConnection);
                });
                table_->setCellWidget(row, ScopeColumn, scope);
            }
        }
        if (table_->rowCount() == 0) {
            empty_->setText(rows_.empty()
                ? fxm_tr("OBSTitles.NoVariablesYetNAddANewVariable")
                : fxm_tr("OBSTitles.NoVariableMatchesTheCurrentView"));
            pages_->setCurrentWidget(empty_);
        } else {
            pages_->setCurrentWidget(table_);
        }
        refresh_state();
        update_actions();
    }

    /* Opens the picker that fits the type of the variable. */
    void pick_value(int index)
    {
        Variable &variable = rows_[index];
        if (variable.type == Type::Color) {
            uint32_t argb = 0xFFFFFFFFu;
            fxm::variables::parse_color_text(variable.value, &argb);
            const QColor chosen = QColorDialog::getColor(
                QColor::fromRgba(argb), this, fxm_tr("OBSTitles.ColorVariable"),
                QColorDialog::ShowAlphaChannel);
            if (!chosen.isValid())
                return;
            char text[10];
            std::snprintf(text, sizeof(text), chosen.alpha() == 255 ? "#%06X" : "#%08X",
                          chosen.alpha() == 255 ? chosen.rgb() & 0xFFFFFFu : chosen.rgba());
            variable.value = text;
        } else {
            const bool image = variable.type == Type::Image;
            const QString start = QFileInfo(QString::fromStdString(variable.value)).absolutePath();
            const QString path = QFileDialog::getOpenFileName(
                this, image ? fxm_tr("OBSTitles.ImageVariable") : fxm_tr("OBSTitles.SoundVariable"),
                start,
                image ? QStringLiteral("Images (*.png *.jpg *.jpeg *.bmp *.gif *.webp *.svg *.tga *.tif *.tiff);;All files (*)")
                      : QStringLiteral("Audio (*.wav *.mp3 *.ogg *.flac *.aac *.m4a *.opus);;All files (*)"));
            if (path.isEmpty())
                return;
            variable.value = path.toStdString();
        }
        rebuild();
    }

    /* Marks problems and overridden globals, and updates the counters. */
    void refresh_state()
    {
        QString problem;
        std::vector<QString> errors(rows_.size());
        for (size_t i = 0; i < rows_.size(); ++i) {
            if (blank(rows_[i]))
                continue;
            const std::string name = fxm::variables::trim(rows_[i].name);
            if (!fxm::variables::valid_name(name)) {
                errors[i] = QStringLiteral("A name is required and cannot contain ! { } or "
                                           "line breaks.");
            } else {
                for (size_t j = 0; j < rows_.size(); ++j) {
                    if (i != j && rows_[j].scope == rows_[i].scope &&
                        fxm::variables::names_equal(fxm::variables::trim(rows_[j].name), name))
                        errors[i] = QStringLiteral("The name \"%1\" is used twice in the same "
                                                   "scope.").arg(QString::fromStdString(name));
                }
            }
            if (errors[i].isEmpty() && rows_[i].type == Type::Color &&
                !rows_[i].value.empty() &&
                !fxm::variables::parse_color_text(rows_[i].value))
                errors[i] = QStringLiteral("A color is written #RRGGBB or #AARRGGBB.");
            if (problem.isEmpty())
                problem = errors[i];
        }

        const QSignalBlocker blocker(table_);
        for (int row = 0; row < table_->rowCount(); ++row) {
            const int index = row_index(row);
            if (index < 0)
                continue;
            const Variable &variable = rows_[index];
            const std::string name = fxm::variables::trim(variable.name);
            const bool overridden = variable.scope == Scope::Global && !name.empty() &&
                                    name_used(name, Scope::Collection);
            const QString tip = !errors[index].isEmpty() ? errors[index]
                : overridden ? QStringLiteral("Overridden by the variable of this scene "
                                              "collection with the same name.")
                             : QStringLiteral("{!%1!}").arg(QString::fromStdString(name));
            for (const int column : {NameColumn, ValueColumn}) {
                QTableWidgetItem *item = table_->item(row, column);
                QFont font = table_->font();
                font.setBold(column == NameColumn);
                font.setItalic(overridden);
                font.setStrikeOut(overridden);
                item->setFont(font);
                uint32_t swatch = 0;
                const bool color_cell = column == ValueColumn && variable.type == Type::Color &&
                    fxm::variables::parse_color_text(variable.value, &swatch);
                item->setData(Qt::BackgroundRole, !errors[index].isEmpty()
                    ? QVariant(QBrush(QColor(220, 60, 60, 90)))
                    : color_cell ? QVariant(QBrush(QColor::fromRgba(swatch)))
                                 : QVariant());
                if (color_cell)
                    item->setForeground(QColor::fromRgba(swatch).lightness() > 140
                                            ? Qt::black : Qt::white);
                item->setToolTip(tip);
            }
        }

        int collection = 0;
        int global = 0;
        for (const Variable &row : rows_)
            ++(row.scope == Scope::Global ? global : collection);
        const int counts[] = {collection + global, collection, global};
        for (int id = 0; id < 3; ++id)
            filter_buttons_[id]->setText(
                filter_captions_[id] + QStringLiteral("  %1").arg(counts[id]));

        status_->setText(problem);
        status_->setStyleSheet(problem.isEmpty() ? QString()
                                                 : fxm_themed(QStringLiteral("color:@error_text;")));
        save_->setEnabled(problem.isEmpty());
    }

    void update_actions()
    {
        const bool any = !selected_indexes().empty();
        duplicate_->setEnabled(any);
        move_->setEnabled(any);
        remove_->setEnabled(any);
    }

    void show_context_menu(const QPoint &point)
    {
        const QModelIndex clicked = table_->indexAt(point);
        if (!clicked.isValid())
            return;
        if (!table_->selectionModel()->isRowSelected(clicked.row(), QModelIndex()))
            table_->selectRow(clicked.row());
        const int index = row_index(clicked.row());
        QMenu menu(this);
        menu.addAction(fxm_tr("OBSTitles.CopyToken"), this, [this, index]() {
            QGuiApplication::clipboard()->setText(QStringLiteral("{!%1!}").arg(
                QString::fromStdString(fxm::variables::trim(rows_[index].name))));
        });
        menu.addSeparator();
        add_scope_actions(menu);
        menu.addSeparator();
        menu.addAction(icon("duplicate.svg"), fxm_tr("OBSTitles.Duplicate"),
                       this, [this]() { duplicate_selected(); });
        menu.addAction(icon("delete.svg"), fxm_tr("OBSTitles.Delete"),
                       this, [this]() { remove_selected(); });
        menu.exec(table_->viewport()->mapToGlobal(point));
    }

    void export_to_file(Filter which, bool selected_only)
    {
        const QString title = fxm_tr("OBSTitles.ExportVariables");
        QString path = QFileDialog::getSaveFileName(
            this, title, QStringLiteral("variables.json"),
            QStringLiteral("JSON files (*.json)"));
        if (path.isEmpty())
            return;
        if (!path.endsWith(QStringLiteral(".json"), Qt::CaseInsensitive))
            path += QStringLiteral(".json");
        const QByteArray json = export_data(which, selected_only);
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly) || file.write(json) != json.size() ||
            !file.commit()) {
            QMessageBox::warning(this, title, file.errorString());
            return;
        }
        if (can_save())
            status_->setText(fxm_tr("OBSTitles.ExportedTo").arg(QFileInfo(path).fileName()));
    }

    void import_from_file()
    {
        const QString title = fxm_tr("OBSTitles.ImportVariables");
        const QString path = QFileDialog::getOpenFileName(
            this, title, QString(), QStringLiteral("JSON files (*.json)"));
        if (path.isEmpty())
            return;
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly) || file.size() > 8 * 1024 * 1024) {
            QMessageBox::warning(this, title, fxm_tr("OBSTitles.TheFileCouldNotBeRead"));
            return;
        }
        std::vector<Variable> incoming;
        QString error;
        int skipped = 0;
        if (!fxm::variables::parse_document(file.readAll(), Scope::Collection, &incoming,
                                            &error, &skipped)) {
            QMessageBox::warning(this, title, error);
            return;
        }

        QDialog options(this);
        options.setWindowTitle(title);
        auto *layout = new QVBoxLayout(&options);
        layout->addWidget(new QLabel(
            QStringLiteral("%1 variable(s) found in %2.")
                .arg(incoming.size()).arg(QFileInfo(path).fileName()), &options));
        auto *form = new QFormLayout();
        auto *destination = new QComboBox(&options);
        destination->addItem(fxm_tr("OBSTitles.TheScopeSavedInTheFile"));
        destination->addItem(fxm_tr("OBSTitles.ThisSceneCollection"));
        destination->addItem(fxm_tr("OBSTitles.Global"));
        auto *conflicts = new QComboBox(&options);
        conflicts->addItem(fxm_tr("OBSTitles.ReplaceTheirValues"));
        conflicts->addItem(fxm_tr("OBSTitles.KeepTheCurrentValues"));
        form->addRow(fxm_tr("OBSTitles.ImportInto"), destination);
        form->addRow(fxm_tr("OBSTitles.ExistingNames"), conflicts);
        layout->addLayout(form);
        auto *box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel,
                                         &options);
        layout->addWidget(box);
        connect(box, &QDialogButtonBox::accepted, &options, &QDialog::accept);
        connect(box, &QDialogButtonBox::rejected, &options, &QDialog::reject);
        if (options.exec() != QDialog::Accepted)
            return;

        std::optional<Scope> force;
        if (destination->currentIndex() > 0)
            force = destination->currentIndex() == 2 ? Scope::Global : Scope::Collection;
        const auto result = import_variables(incoming, conflicts->currentIndex() == 0, force);
        if (can_save())
            status_->setText(
                QStringLiteral("Imported: %1 added, %2 replaced, %3 kept, %4 skipped. "
                               "Press Save to apply.")
                    .arg(result.added).arg(result.replaced).arg(result.kept).arg(skipped));
    }

    std::vector<Variable> rows_;
    std::vector<LinkSource> sources_;
    QComboBox *default_on_air_ = nullptr;
    IconProvider icons_;
    QButtonGroup *filters_ = nullptr;
    QToolButton *filter_buttons_[3] = {};
    QString filter_captions_[3];
    QLineEdit *search_ = nullptr;
    QToolButton *duplicate_ = nullptr;
    QToolButton *move_ = nullptr;
    QToolButton *remove_ = nullptr;
    QStackedWidget *pages_ = nullptr;
    QTableWidget *table_ = nullptr;
    QLabel *empty_ = nullptr;
    QLabel *status_ = nullptr;
    QPushButton *save_ = nullptr;
};
