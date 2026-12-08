#pragma once

#include "title-variables.h"
#include "title-localization.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QComboBox>
#include <QCompleter>
#include <QContextMenuEvent>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFocusEvent>
#include <QFormLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QMimeData>
#include <QPointer>
#include <QPushButton>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QStandardItemModel>
#include <QTextBlock>
#include <QTextCursor>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <functional>
#include <optional>

/* A cue value has two views. While it is being edited the field holds the
 * authored text, {!NAME!} tokens included; otherwise it shows each token's
 * current value in italics. Always read and write the authored text through
 * raw_text()/set_raw_text(): toPlainText() is only what is on screen.
 *
 * Variables can be inserted three ways while editing: typing "{!" opens an
 * autocomplete list of the defined variables, and the context menu offers
 * "Insert Variable" (pick an existing one) and "New Variable..." (define one,
 * then insert it). All three insert the token at the text cursor. */
class LiveTextCueField : public QPlainTextEdit {
public:
    explicit LiveTextCueField(const QString &text, QWidget *parent = nullptr)
        : QPlainTextEdit(parent), raw_text_(text)
    {
        setPlainText(text);
        update_tooltip(text);
        setLineWrapMode(QPlainTextEdit::WidgetWidth);
        setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setTabChangesFocus(true);
        /* Cue text is an operator-editable control, not a type-to-select
         * target.  Only a direct pointer click may begin an editing session;
         * OBS hotkeys and QTableView keyboard search must leave it untouched. */
        setFocusPolicy(Qt::ClickFocus);
        document()->setDocumentMargin(0.0);
        setFrameShape(QFrame::NoFrame);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        connect(this, &QPlainTextEdit::textChanged, this, [this]() {
            update_tooltip(toPlainText());
        });
        show_variable_values();
    }

    QString raw_text() const
    {
        return showing_values_ ? raw_text_ : toPlainText();
    }

    void set_raw_text(const QString &text)
    {
        replace_document_text(text);
        raw_text_ = text;
        showing_values_ = false;
        if (!edit_focus_armed_)
            show_variable_values();
    }

    void update_tooltip(const QString &text)
    {
        setToolTip(text);
        if (viewport())
            viewport()->setToolTip(text);
    }

    /* Called after "New Variable..." changed the shared variable store, so the
     * owner can persist it. The field itself is not rebuilt. */
    std::function<void()> variables_changed;

    /* Lets the owner append its own actions to the context menu. Do not give
     * this widget Qt::CustomContextMenu instead: that bypasses the whole menu,
     * variable actions included. The returned handler runs only when one of the
     * appended actions is chosen, after the edit has been committed. */
    using ContextActionHandler = std::function<void(QAction *)>;
    std::function<ContextActionHandler(QMenu &)> extend_context_menu;

    std::function<void(const QString &)> editing_finished;
    std::function<void(bool)> focus_changed;

    /* True for widgets of a menu, dialog or autocomplete list this field has
     * open. Clicks there must not end the editing session. Walks parents across
     * window boundaries (submenus and dialogs are separate windows). */
    bool owns_transient_widget(const QWidget *widget) const
    {
        auto within = [widget](const QWidget *root) {
            if (!root)
                return false;
            for (const QWidget *w = widget; w; w = w->parentWidget()) {
                if (w == root)
                    return true;
            }
            return false;
        };
        return within(transient_.data()) ||
               (completion_visible() && within(completer_->popup()));
    }

    /* For an application-wide event filter: a mouse press delivered to anything
     * outside the field being edited (and outside its menu, dialog or list) ends
     * that edit session. */
    static void release_focus_on_outside_press(QObject *watched)
    {
        LiveTextCueField *active = nullptr;
        for (QWidget *focus = QApplication::focusWidget(); focus && !active;
             focus = focus->parentWidget())
            active = dynamic_cast<LiveTextCueField *>(focus);
        if (!active)
            return;
        QWidget *pressed = qobject_cast<QWidget *>(watched);
        if (!pressed)
            return; // the window's copy of the press; the widget's one follows
        const bool inside = pressed == active || active->isAncestorOf(pressed) ||
            active->owns_transient_widget(pressed);
        if (!inside)
            active->clearFocus();
    }

    /* Re-resolves the at-rest view after the variable table changed. A field
     * that is being edited keeps its authored text untouched. */
    void refresh_variable_values()
    {
        if (!edit_focus_armed_)
            set_raw_text(raw_text());
    }

    bool completion_visible() const
    {
        return completer_ && completer_->popup() && completer_->popup()->isVisible();
    }

protected:
    void mousePressEvent(QMouseEvent *event) override
    {
        edit_focus_armed_ = true;
        // Swap before the base class places the cursor in the text.
        show_authored_text();
        QPlainTextEdit::mousePressEvent(event);
        /* Qt's text control ignores a right press, which would propagate it to
         * the cell and table and read there as a click outside this field. */
        if (event)
            event->accept();
        /* A right click places the cursor where a variable will be inserted,
         * unless it lands inside an existing selection (which it then replaces). */
        if (event && event->button() == Qt::RightButton && !isReadOnly()) {
            const int position = cursorForPosition(event->pos()).position();
            const QTextCursor current = textCursor();
            if (!current.hasSelection() || position < current.selectionStart() ||
                position > current.selectionEnd()) {
                QTextCursor moved = textCursor();
                moved.setPosition(position);
                setTextCursor(moved);
            }
        }
    }

    void mouseDoubleClickEvent(QMouseEvent *event) override
    {
        // Qt delivers a separate double-click event, not a second press. Arm
        // editing before focus/word selection so the hotkey guard cannot
        // reject typing or a queued focus check return focus to the table.
        if (event && event->button() == Qt::LeftButton) {
            edit_focus_armed_ = true;
            show_authored_text();
            setFocus(Qt::MouseFocusReason);
        }
        QPlainTextEdit::mouseDoubleClickEvent(event);
    }

    void focusInEvent(QFocusEvent *event) override
    {
        /* A QTableView may try to transfer focus to the widget in its current
         * cell when it receives a printable key.  A live-cue value must only
         * become editable after an explicit pointer click or keyboard focus
         * traversal; otherwise an operator hotkey (notably a numpad cue key)
         * can unexpectedly overwrite the cue text. */
        QPlainTextEdit::focusInEvent(event);
        if (!edit_focus_armed_) {
            const QPointer<LiveTextCueField> guard(this);
            QTimer::singleShot(0, this, [guard]() {
                if (!guard || guard->edit_focus_armed_ || !guard->hasFocus())
                    return;
                QWidget *ancestor = guard->parentWidget();
                while (ancestor &&
                       !qobject_cast<QAbstractItemView *>(ancestor))
                    ancestor = ancestor->parentWidget();
                if (ancestor)
                    ancestor->setFocus(Qt::OtherFocusReason);
                else
                    guard->clearFocus();
            });
        }
        if (!session_open_) {
            session_open_ = true;
            if (focus_changed)
                focus_changed(true);
        }
    }

    void keyPressEvent(QKeyEvent *event) override
    {
        if (!edit_focus_armed_) {
            if (event)
                event->ignore();
            return;
        }
        if (event && completion_visible()) {
            switch (event->key()) {
            case Qt::Key_Return:
            case Qt::Key_Enter:
            case Qt::Key_Tab:
            case Qt::Key_Backtab:
            case Qt::Key_Escape:
                // Let the completer accept or dismiss the suggestion.
                event->ignore();
                return;
            default:
                break;
            }
        }
        if (event && (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) &&
            !event->modifiers().testFlag(Qt::ShiftModifier)) {
            if (editing_finished)
                editing_finished(raw_text());
            focusNextChild();
            if (hasFocus())
                clearFocus();
            event->accept();
            return;
        }

        // A literal newline is intentionally available only through Shift+Enter.
        QPlainTextEdit::keyPressEvent(event);
        update_completion();
    }

    void contextMenuEvent(QContextMenuEvent *event) override
    {
        if (!event)
            return;
        hide_completion();
        const bool editable = !isReadOnly() && !showing_values_ && edit_focus_armed_;
        QPointer<QMenu> menu(createStandardContextMenu());
        if (!menu)
            return;
        menu->addSeparator();
        QMenu *insert_menu = menu->addMenu(fxm_tr("OBSTitles.InsertVariable"));
        const auto variables = fxm::variables::Store::instance().effective();
        if (variables.empty())
            insert_menu->addAction(fxm_tr("OBSTitles.NoVariablesDefined"))->setEnabled(false);
        for (const auto &variable : variables) {
            QString label = variable_label(variable);
            label.replace(QLatin1Char('&'), QStringLiteral("&&"));
            QAction *action = insert_menu->addAction(label);
            action->setData(QString::fromStdString(variable.name));
            action->setToolTip(QString::fromStdString(variable.current()));
        }
        insert_menu->setToolTipsVisible(true);
        insert_menu->setEnabled(editable);
        QAction *new_action = menu->addAction(fxm_tr("OBSTitles.NewVariable"));
        new_action->setEnabled(editable);

        ContextActionHandler owner_handler;
        QList<QAction *> owner_actions;
        if (extend_context_menu) {
            menu->addSeparator();
            const QList<QAction *> own = menu->actions();
            owner_handler = extend_context_menu(*menu);
            for (QAction *action : menu->actions()) {
                if (!own.contains(action))
                    owner_actions.append(action);
            }
        }

        const QPointer<LiveTextCueField> guard(this);
        const QPoint global = event->globalPos();
        QAction *chosen = run_transient(menu.data(), [&]() { return menu->exec(global); });
        if (guard && menu && chosen && owner_handler && owner_actions.contains(chosen)) {
            /* The menu must survive the field: the owner may rebuild the table
             * while committing or handling the action. */
            menu->setParent(nullptr, menu->windowFlags());
            const QPointer<QMenu> kept(menu);
            const QPointer<QAction> action(chosen);
            clearFocus(); // commits the cue before the owner acts on it
            QTimer::singleShot(0, qApp, [owner_handler, kept, action]() {
                if (action)
                    owner_handler(action.data());
                if (kept)
                    kept->deleteLater();
            });
            return;
        }
        bool create = false;
        QString name;
        if (menu && chosen) {
            create = chosen == new_action;
            name = chosen->data().toString();
        }
        if (menu)
            menu->deleteLater();
        if (!guard || !editable)
            return;
        if (create)
            create_variable_interactively();
        else if (!name.isEmpty())
            insert_variable_token(name);
    }

    void focusOutEvent(QFocusEvent *event) override
    {
        /* Our own context menu, autocomplete list and New Variable dialog take
         * focus temporarily; that is still the same editing session. */
        if (suspend_focus_out_ || (event && event->reason() == Qt::PopupFocusReason)) {
            QPlainTextEdit::focusOutEvent(event);
            return;
        }
        hide_completion();
        const QString text = raw_text();
        edit_focus_armed_ = false;
        QPlainTextEdit::focusOutEvent(event);
        if (editing_finished)
            editing_finished(text);
        if (!showing_values_)
            show_variable_values();
        const bool session_was_open = session_open_;
        session_open_ = false;
        if (session_was_open && focus_changed) {
            const auto callback = focus_changed;
            QTimer::singleShot(0, qApp, [callback]() { callback(false); });
        }
    }

    bool canInsertFromMimeData(const QMimeData *source) const override
    {
        // A drop must not edit the resolved view, which is never committed.
        return !showing_values_ && QPlainTextEdit::canInsertFromMimeData(source);
    }

private:
    static constexpr int kVariableNameRole = Qt::UserRole + 1;

    static QString variable_token(const QString &name)
    {
        return QStringLiteral("{!") + name + QStringLiteral("!}");
    }

    static QString variable_label(const fxm::variables::Variable &variable)
    {
        QString value = QString::fromStdString(variable.current());
        value.replace(QLatin1Char('\r'), QLatin1Char(' '));
        value.replace(QLatin1Char('\n'), QLatin1Char(' '));
        if (value.size() > 48)
            value = value.left(47) + QChar(0x2026);
        if (value.isEmpty())
            value = QStringLiteral("(empty)");
        QString label = QString::fromStdString(variable.name) + QStringLiteral("  ") +
                        QChar(0x2014) + QStringLiteral("  ") + value;
        if (variable.scope == fxm::variables::Scope::Global)
            label += QStringLiteral("  (global)");
        return label;
    }

    /* Runs a modal menu/dialog without ending the edit session, then returns
     * keyboard focus to the field. */
    template <typename Fn>
    auto run_transient(QWidget *window, Fn &&fn) -> decltype(fn())
    {
        const QPointer<LiveTextCueField> guard(this);
        transient_ = window;
        suspend_focus_out_ = true;
        auto result = fn();
        if (guard) {
            transient_ = nullptr;
            suspend_focus_out_ = false;
            if (edit_focus_armed_ && !hasFocus())
                setFocus(Qt::PopupFocusReason);
        }
        return result;
    }

    void insert_variable_token(const QString &name)
    {
        if (isReadOnly() || name.isEmpty())
            return;
        show_authored_text();
        QTextCursor cursor = textCursor();
        cursor.insertText(variable_token(name));
        setTextCursor(cursor);
    }

    void create_variable_interactively()
    {
        QDialog dialog(this);
        dialog.setWindowTitle(fxm_tr("OBSTitles.NewVariable2"));
        auto *layout = new QVBoxLayout(&dialog);
        auto *form = new QFormLayout();
        auto *name_edit = new QLineEdit(&dialog);
        auto *value_edit = new QLineEdit(&dialog);
        name_edit->setPlaceholderText(fxm_tr("OBSTitles.EGGUESTPlaceholder"));
        // Selected text becomes the value; the token then replaces it.
        QString selected = textCursor().selectedText();
        selected.replace(QChar::ParagraphSeparator, QLatin1Char(' '));
        value_edit->setText(selected);
        form->addRow(fxm_tr("OBSTitles.Name"), name_edit);
        form->addRow(fxm_tr("OBSTitles.ChartValue"), value_edit);
        auto *scope_combo = new QComboBox(&dialog);
        scope_combo->addItem(fxm_tr("OBSTitles.ThisSceneCollection"));
        scope_combo->addItem(fxm_tr("OBSTitles.GlobalAllSceneCollections"));
        form->addRow(fxm_tr("OBSTitles.Scope"), scope_combo);
        layout->addLayout(form);
        auto *status = new QLabel(&dialog);
        status->setWordWrap(true);
        layout->addWidget(status);
        auto *box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
        layout->addWidget(box);
        QPushButton *ok = box->button(QDialogButtonBox::Ok);
        connect(box, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        connect(box, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

        auto selected_scope = [scope_combo]() {
            return scope_combo->currentIndex() == 1 ? fxm::variables::Scope::Global
                                                    : fxm::variables::Scope::Collection;
        };
        auto validate = [name_edit, status, ok, selected_scope]() {
            const std::string name = fxm::variables::trim(name_edit->text().toStdString());
            if (name.empty()) {
                status->setText(QString());
                ok->setText(fxm_tr("OBSTitles.Add"));
                ok->setEnabled(false);
                return;
            }
            if (!fxm::variables::valid_name(name)) {
                status->setText(fxm_tr("OBSTitles.VariableNameInvalidMessage"));
                ok->setEnabled(false);
                return;
            }
            const auto scope = selected_scope();
            bool exists = false;
            bool overridden = false;
            for (const auto &variable : fxm::variables::Store::instance().all()) {
                if (!fxm::variables::names_equal(variable.name, name))
                    continue;
                exists = exists || variable.scope == scope;
                overridden = overridden || (scope == fxm::variables::Scope::Global &&
                    variable.scope == fxm::variables::Scope::Collection);
            }
            QStringList notes;
            if (exists)
                notes << QStringLiteral("This variable already exists. Its value will be "
                                        "updated for every cue that uses it.");
            if (overridden)
                notes << QStringLiteral("This scene collection has its own variable with "
                                        "this name, which overrides the global one here.");
            status->setText(notes.join(QLatin1Char(' ')));
            ok->setText(exists ? fxm_tr("OBSTitles.Update") : fxm_tr("OBSTitles.Add"));
            ok->setEnabled(true);
        };
        /* Typing an existing name selects the scope it currently resolves to. */
        connect(name_edit, &QLineEdit::textChanged, &dialog,
                [scope_combo, validate](const QString &text) {
            const std::string name = fxm::variables::trim(text.toStdString());
            for (const auto &variable : fxm::variables::Store::instance().effective()) {
                if (fxm::variables::names_equal(variable.name, name))
                    scope_combo->setCurrentIndex(
                        variable.scope == fxm::variables::Scope::Global ? 1 : 0);
            }
            validate();
        });
        connect(scope_combo, qOverload<int>(&QComboBox::currentIndexChanged), &dialog,
                [validate](int) { validate(); });
        validate();
        name_edit->setFocus();
        dialog.resize(360, dialog.sizeHint().height());

        const QPointer<LiveTextCueField> guard(this);
        const int result = run_transient(&dialog, [&]() { return dialog.exec(); });
        if (!guard || result != QDialog::Accepted)
            return;
        add_or_update_variable(name_edit->text(), value_edit->text(), selected_scope());
    }

public:
    /* Stores NAME=VALUE (updating the value when NAME already exists), inserts
     * its token at the cursor and notifies variables_changed. Without a scope,
     * the variable NAME resolves to is updated, and a new one belongs to the
     * scene collection. Returns false for an invalid name. Public so tests can
     * drive it without the modal dialog. */
    bool add_or_update_variable(const QString &name_text, const QString &value_text,
                                std::optional<fxm::variables::Scope> scope = std::nullopt)
    {
        const std::string name = fxm::variables::trim(name_text.toStdString());
        if (!fxm::variables::valid_name(name) || isReadOnly())
            return false;
        auto variables = fxm::variables::Store::instance().all();
        std::string stored_name = name;
        bool found = false;
        for (auto &variable : variables) {
            if (fxm::variables::names_equal(variable.name, name) &&
                (!scope || variable.scope == *scope)) {
                variable.value = value_text.toStdString();
                stored_name = variable.name;
                found = true;
                break;
            }
        }
        if (!found)
            variables.push_back({name, value_text.toStdString(),
                                 scope.value_or(fxm::variables::Scope::Collection)});
        const bool changed = fxm::variables::Store::instance().set_all(variables);
        insert_variable_token(QString::fromStdString(stored_name));
        if (changed && variables_changed)
            variables_changed();
        return true;
    }

private:
    void ensure_completer()
    {
        if (completer_)
            return;
        completion_model_ = new QStandardItemModel(this);
        completer_ = new QCompleter(completion_model_, this);
        completer_->setWidget(this);
        completer_->setCompletionMode(QCompleter::PopupCompletion);
        completer_->setCaseSensitivity(Qt::CaseInsensitive);
        completer_->setFilterMode(Qt::MatchContains);
        completer_->setCompletionRole(kVariableNameRole);
        completer_->setMaxVisibleItems(10);
        connect(completer_, qOverload<const QString &>(&QCompleter::activated), this,
                [this](const QString &name) { insert_completion(name); });
    }

    void hide_completion()
    {
        completion_start_ = -1;
        if (completion_visible())
            completer_->popup()->hide();
    }

    /* Shows the variable list while the cursor follows an unfinished "{!..."
     * token in the current line, filtered by what was typed after "{!". */
    void update_completion()
    {
        if (showing_values_ || isReadOnly() || !edit_focus_armed_) {
            hide_completion();
            return;
        }
        const QTextCursor cursor = textCursor();
        if (cursor.hasSelection()) {
            hide_completion();
            return;
        }
        const QString before = cursor.block().text().left(cursor.positionInBlock());
        const int open = before.lastIndexOf(QStringLiteral("{!"));
        if (open < 0) {
            hide_completion();
            return;
        }
        const QString typed = before.mid(open + 2);
        if (typed.size() > 128 || typed.contains(QLatin1Char('!')) ||
            typed.contains(QLatin1Char('{')) || typed.contains(QLatin1Char('}'))) {
            hide_completion();
            return;
        }
        const auto variables = fxm::variables::Store::instance().effective();
        if (variables.empty()) {
            hide_completion();
            return;
        }
        ensure_completer();
        const uint64_t revision = fxm::variables::Store::instance().revision();
        if (completion_revision_ != revision || completion_model_->rowCount() == 0) {
            completion_model_->clear();
            for (const auto &variable : variables) {
                auto *item = new QStandardItem(variable_label(variable));
                item->setData(QString::fromStdString(variable.name), kVariableNameRole);
                item->setToolTip(QString::fromStdString(variable.value));
                item->setEditable(false);
                completion_model_->appendRow(item);
            }
            completion_revision_ = revision;
        }
        completion_start_ = cursor.block().position() + open;
        completer_->setCompletionPrefix(typed.trimmed());
        if (completer_->completionCount() == 0) {
            hide_completion();
            return;
        }
        QAbstractItemView *popup = completer_->popup();
        popup->setCurrentIndex(completer_->completionModel()->index(0, 0));
        QRect rect = cursorRect();
        rect.translate(viewport()->pos());
        const int width = popup->sizeHintForColumn(0) +
                          popup->verticalScrollBar()->sizeHint().width() + 8;
        rect.setWidth(std::clamp(width, 200, 460));
        completer_->complete(rect);
    }

public:
    /* Replaces the typed "{!prefix" (and the rest of the token when the cursor
     * sits inside an existing one) with the complete {!NAME!} token. Public so
     * tests can accept a suggestion without a native popup. */
    void insert_completion(const QString &name)
    {
        if (completion_start_ < 0 || name.isEmpty() || isReadOnly() || showing_values_)
            return;
        QTextCursor cursor = textCursor();
        const int end = cursor.position();
        if (end < completion_start_) {
            completion_start_ = -1;
            return;
        }
        int extra = 0;
        const QString after = cursor.block().text().mid(cursor.positionInBlock());
        const int close = after.indexOf(QStringLiteral("!}"));
        if (close >= 0) {
            const QString middle = after.left(close);
            if (!middle.contains(QLatin1Char('!')) && !middle.contains(QLatin1Char('{')) &&
                !middle.contains(QLatin1Char('}')))
                extra = close + 2;
        }
        cursor.setPosition(completion_start_);
        cursor.setPosition(end + extra, QTextCursor::KeepAnchor);
        cursor.insertText(variable_token(name));
        setTextCursor(cursor);
        if (completion_visible())
            completer_->popup()->hide();
        completion_start_ = -1;
    }

    /* The autocomplete list, for tests. */
    QCompleter *variable_completer() const { return completer_; }

private:
    void replace_document_text(const QString &text)
    {
        {
            const QSignalBlocker blocker(this);
            setPlainText(text);
            QTextCursor cursor(document());
            cursor.select(QTextCursor::Document);
            cursor.setCharFormat(QTextCharFormat());
            setCurrentCharFormat(QTextCharFormat());
        }
        update_tooltip(text);
    }

    void show_variable_values()
    {
        const QString authored = raw_text();
        std::vector<fxm::variables::Span> spans;
        const std::string expanded =
            fxm::variables::expand(authored.toStdString(), &spans);
        if (spans.empty())
            return;

        raw_text_ = authored;
        showing_values_ = true;
        {
            const QSignalBlocker blocker(this);
            clear();
            QTextCursor cursor(document());
            const QTextCharFormat plain;
            QTextCharFormat value;
            value.setFontItalic(true);
            auto insert = [&](size_t start, size_t end, const QTextCharFormat &format) {
                if (end > start)
                    cursor.insertText(QString::fromUtf8(expanded.data() + start,
                                                        static_cast<int>(end - start)),
                                      format);
            };
            size_t done = 0;
            for (const auto &span : spans) {
                insert(done, span.start, plain);
                insert(span.start, span.end, value);
                done = span.end;
            }
            insert(done, expanded.size(), plain);
        }
        update_tooltip(toPlainText());
    }

    void show_authored_text()
    {
        if (!showing_values_ || isReadOnly())
            return;
        replace_document_text(raw_text_);
        showing_values_ = false;
    }

    QString raw_text_;
    bool showing_values_ = false;
    bool edit_focus_armed_ = false;
    bool suspend_focus_out_ = false;
    bool session_open_ = false;
    QPointer<QWidget> transient_;
    QCompleter *completer_ = nullptr;
    QStandardItemModel *completion_model_ = nullptr;
    uint64_t completion_revision_ = ~uint64_t(0);
    int completion_start_ = -1;
};
