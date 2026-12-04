#pragma once

#include "obs-dock-style.h"
#include "title-variables-settings.h"

#include <QAbstractItemView>
#include <QButtonGroup>
#include <QClipboard>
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
#include <functional>
#include <set>

/* Editor for the title variables of the current scene collection and the global
 * ones. It works on a copy: nothing changes until the dialog is accepted, after
 * which the owner stores variables(). No Q_OBJECT, so it stays header-only. */
class VariablesDialog : public QDialog {
public:
    using Variable = fxm::variables::Variable;
    using Scope = fxm::variables::Scope;
    using IconProvider = std::function<QIcon(const char *)>;
    enum class Filter { All, Collection, Global };
    enum Column { NameColumn, ValueColumn, ScopeColumn, ColumnCount };

    VariablesDialog(const std::vector<Variable> &variables, const QString &collection_name,
                    IconProvider icons = {}, QWidget *parent = nullptr)
        : QDialog(parent), rows_(variables), icons_(std::move(icons))
    {
        setObjectName(QStringLiteral("FxmVariablesDialog"));
        setWindowTitle(QStringLiteral("Variables"));
        resize(760, 520);
        setMinimumSize(600, 380);

        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(16, 14, 16, 14);
        layout->setSpacing(10);

        auto *heading = new QLabel(QStringLiteral("Variables"), this);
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
            ? QStringLiteral("This collection") : collection_name;
        const QString collection_tip =
            QStringLiteral("Variables saved with the scene collection \"%1\"")
                .arg(collection_caption);
        if (collection_caption.size() > 28)
            collection_caption = collection_caption.left(27) + QChar(0x2026);
        const QString captions[] = {QStringLiteral("All"), collection_caption,
                                    QStringLiteral("Global")};
        const QString tips[] = {QStringLiteral("Every variable"), collection_tip,
                                QStringLiteral("Variables shared by all scene collections")};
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
        search_->setPlaceholderText(QStringLiteral("Search name or value"));
        search_->setClearButtonEnabled(true);
        search_->setMinimumWidth(200);
        filter_row->addWidget(search_);
        layout->addLayout(filter_row);

        auto *actions = new QHBoxLayout();
        actions->setSpacing(6);
        auto *add = tool_button("add.svg", QStringLiteral("New variable"),
                                QStringLiteral("Add a variable (Ctrl+N)"));
        duplicate_ = tool_button("duplicate.svg", QStringLiteral("Duplicate"),
                                 QStringLiteral("Duplicate the selected variables"));
        move_ = tool_button("swap.svg", QStringLiteral("Change scope"),
                            QStringLiteral("Move the selected variables between this scene "
                                           "collection and global"));
        remove_ = tool_button("delete.svg", QStringLiteral("Delete"),
                              QStringLiteral("Delete the selected variables (Del)"));
        auto *import_button = tool_button("import.svg", QStringLiteral("Import"),
                                          QStringLiteral("Import variables from a file"));
        auto *export_button = tool_button("export.svg", QStringLiteral("Export"),
                                          QStringLiteral("Export variables to a file"));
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
        export_menu->addAction(QStringLiteral("All variables..."), this,
                               [this]() { export_to_file(Filter::All, false); });
        export_menu->addAction(QStringLiteral("This scene collection..."), this,
                               [this]() { export_to_file(Filter::Collection, false); });
        export_menu->addAction(QStringLiteral("Global variables..."), this,
                               [this]() { export_to_file(Filter::Global, false); });
        QAction *export_selected = export_menu->addAction(
            QStringLiteral("Selected variables..."), this,
            [this]() { export_to_file(Filter::All, true); });
        connect(export_menu, &QMenu::aboutToShow, this, [this, export_selected]() {
            export_selected->setEnabled(!selected_indexes().empty());
        });
        export_button->setMenu(export_menu);
        export_button->setPopupMode(QToolButton::InstantPopup);

        pages_ = new QStackedWidget(this);
        table_ = new QTableWidget(0, ColumnCount, pages_);
        table_->setHorizontalHeaderLabels({QStringLiteral("Name"), QStringLiteral("Value"),
                                           QStringLiteral("Scope")});
        table_->horizontalHeader()->setSectionResizeMode(NameColumn, QHeaderView::Interactive);
        table_->horizontalHeader()->setSectionResizeMode(ValueColumn, QHeaderView::Stretch);
        table_->horizontalHeader()->setSectionResizeMode(ScopeColumn, QHeaderView::Fixed);
        table_->horizontalHeader()->setHighlightSections(false);
        table_->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        table_->setColumnWidth(NameColumn, 200);
        table_->setColumnWidth(ScopeColumn, 160);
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
                "$ QTableWidget QComboBox{margin:5px 8px;padding:1px 8px;}");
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
            else if (item->column() == ValueColumn)
                rows_[index].value = item->text().toStdString();
            refresh_state();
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
            if (!blank(row))
                result.push_back({fxm::variables::trim(row.name), row.value, row.scope});
        }
        return result;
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
        return fxm::variables::trim(row.name).empty() && row.value.empty();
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

    void add_scope_actions(QMenu &menu)
    {
        menu.addAction(icon("folder.svg"), QStringLiteral("Move to this scene collection"),
                       this, [this]() { set_selected_scope(Scope::Collection); });
        menu.addAction(icon("globe.svg"), QStringLiteral("Make global"),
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
                table_->setItem(row, ValueColumn, new QTableWidgetItem(value));
                auto *scope_item = new QTableWidgetItem();
                scope_item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
                table_->setItem(row, ScopeColumn, scope_item);
                auto *scope = new QComboBox(table_);
                scope->addItem(icon("folder.svg"), QStringLiteral("Collection"));
                scope->addItem(icon("globe.svg"), QStringLiteral("Global"));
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
                ? QStringLiteral("No variables yet.\nAdd a new variable or import a file.")
                : QStringLiteral("No variable matches the current view."));
            pages_->setCurrentWidget(empty_);
        } else {
            pages_->setCurrentWidget(table_);
        }
        refresh_state();
        update_actions();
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
                item->setData(Qt::BackgroundRole, errors[index].isEmpty()
                    ? QVariant() : QVariant(QBrush(QColor(220, 60, 60, 90))));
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
                                                 : QStringLiteral("color:#e5534b;"));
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
        menu.addAction(QStringLiteral("Copy token"), this, [this, index]() {
            QGuiApplication::clipboard()->setText(QStringLiteral("{!%1!}").arg(
                QString::fromStdString(fxm::variables::trim(rows_[index].name))));
        });
        menu.addSeparator();
        add_scope_actions(menu);
        menu.addSeparator();
        menu.addAction(icon("duplicate.svg"), QStringLiteral("Duplicate"),
                       this, [this]() { duplicate_selected(); });
        menu.addAction(icon("delete.svg"), QStringLiteral("Delete"),
                       this, [this]() { remove_selected(); });
        menu.exec(table_->viewport()->mapToGlobal(point));
    }

    void export_to_file(Filter which, bool selected_only)
    {
        const QString title = QStringLiteral("Export variables");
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
            status_->setText(QStringLiteral("Exported to %1").arg(QFileInfo(path).fileName()));
    }

    void import_from_file()
    {
        const QString title = QStringLiteral("Import variables");
        const QString path = QFileDialog::getOpenFileName(
            this, title, QString(), QStringLiteral("JSON files (*.json)"));
        if (path.isEmpty())
            return;
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly) || file.size() > 8 * 1024 * 1024) {
            QMessageBox::warning(this, title, QStringLiteral("The file could not be read."));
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
        destination->addItem(QStringLiteral("The scope saved in the file"));
        destination->addItem(QStringLiteral("This scene collection"));
        destination->addItem(QStringLiteral("Global"));
        auto *conflicts = new QComboBox(&options);
        conflicts->addItem(QStringLiteral("Replace their values"));
        conflicts->addItem(QStringLiteral("Keep the current values"));
        form->addRow(QStringLiteral("Import into"), destination);
        form->addRow(QStringLiteral("Existing names"), conflicts);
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
