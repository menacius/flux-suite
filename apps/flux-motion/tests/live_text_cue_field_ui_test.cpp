#include "live-text-cue-field.h"
#include <QTableWidget>
#include <QTextCursor>
#include <QWindow>
#include <cstdlib>
#include <iostream>

static void require(bool condition, const char *message)
{
    if (!condition) { std::cerr << message << '\n'; std::exit(1); }
}

static void double_click_word(LiveTextCueField &field)
{
    QTextCursor cursor = field.textCursor();
    cursor.setPosition(2);
    const QPoint point = field.cursorRect(cursor).center();
    QMouseEvent event(QEvent::MouseButtonDblClick, point,
        field.viewport()->mapToGlobal(point), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(field.viewport(), &event);
    QMouseEvent release(QEvent::MouseButtonRelease, point,
        field.viewport()->mapToGlobal(point), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(field.viewport(), &release);
    QApplication::processEvents();
}

static void type(LiveTextCueField &field, const QString &text)
{
    QKeyEvent event(QEvent::KeyPress, Qt::Key_X, Qt::NoModifier, text);
    QApplication::sendEvent(&field, &event);
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QTableWidget table(1, 1);
    auto *field = new LiveTextCueField(QStringLiteral("Hello world"), &table);
    table.setCellWidget(0, 0, field);
    table.setColumnWidth(0, 260);
    table.setRowHeight(0, 80);
    table.resize(360, 180);
    table.show(); table.activateWindow(); table.setFocus();
    QApplication::processEvents();
    // Qt can deliver a double-click directly without another mousePressEvent.
    // Word selection must grant editing focus just like a normal pointer click.
    double_click_word(*field);
    require(field->textCursor().selectedText() == QStringLiteral("Hello"), "Double click selects the word");
    require(field->hasFocus(), "Double click retains editing focus");
    type(*field, QStringLiteral("Changed"));
    require(field->toPlainText() == QStringLiteral("Changed world"), "Typing replaces the selected word");
    QString committed;
    field->editing_finished = [&](const QString &text) { committed = text; };
    table.setFocus(); QApplication::processEvents();
    require(committed == QStringLiteral("Changed world"), "Focus loss commits the edited cue");
    // Preserve the protection against accidental OBS hotkey/table-search input.
    type(*field, QStringLiteral("9"));
    require(field->toPlainText() == committed, "Typing without pointer edit focus cannot overwrite a cue");
    field->setFocus(Qt::OtherFocusReason); QApplication::processEvents();
    require(!field->hasFocus(), "Programmatic focus does not arm editing");
    field->setReadOnly(true);
    double_click_word(*field);
    const auto read_only_text = field->toPlainText();
    type(*field, QStringLiteral("No"));
    require(field->toPlainText() == read_only_text, "Managed read-only values remain protected");
    field->editing_finished = {};

    // Variables: resolved in italics at rest, authored token while editing.
    fxm::variables::Store::instance().set_all({{"NAME", "Maria"}});
    field->setReadOnly(false);
    table.setFocus(); QApplication::processEvents();
    field->set_raw_text(QStringLiteral("Hello {!NAME!}"));
    require(field->toPlainText() == QStringLiteral("Hello Maria"), "At rest the value is shown");
    require(field->raw_text() == QStringLiteral("Hello {!NAME!}"), "The authored token is kept");
    QTextCursor probe = field->textCursor();
    probe.setPosition(3);
    require(!probe.charFormat().fontItalic(), "Plain text stays upright");
    probe.setPosition(9);
    require(probe.charFormat().fontItalic(), "The variable value is italic");
    committed.clear();
    field->editing_finished = [&](const QString &text) { committed = text; };
    field->setFocus(Qt::OtherFocusReason); QApplication::processEvents();
    require(committed != QStringLiteral("Hello Maria"), "A focus bounce never commits the value");
    double_click_word(*field);
    require(field->toPlainText() == QStringLiteral("Hello {!NAME!}"), "Editing shows the token again");
    probe = field->textCursor();
    probe.setPosition(9);
    require(!probe.charFormat().fontItalic(), "The authored text is upright");
    table.setFocus(); QApplication::processEvents();
    require(committed == QStringLiteral("Hello {!NAME!}"), "The token is committed");
    require(field->toPlainText() == QStringLiteral("Hello Maria"), "The value returns after editing");
    field->set_raw_text(QStringLiteral("{!UNKNOWN!}"));
    require(field->toPlainText() == QStringLiteral("{!UNKNOWN!}"), "Unknown variables stay literal");
    field->editing_finished = {};

    // Autocomplete: typing "{!" lists the variables and inserts the full token.
    field->set_raw_text(QStringLiteral("Hello world"));
    double_click_word(*field);
    field->set_raw_text(QStringLiteral("Hi "));
    QTextCursor end_cursor = field->textCursor();
    end_cursor.movePosition(QTextCursor::End);
    field->setTextCursor(end_cursor);
    type(*field, QStringLiteral("{"));
    require(!field->completion_visible(), "A lone brace does not open the list");
    type(*field, QStringLiteral("!"));
    type(*field, QStringLiteral("m"));
    require(field->variable_completer() != nullptr, "Typing {! creates the variable list");
    require(field->variable_completer()->completionCount() == 1, "The list filters by the typed name");
    require(field->variable_completer()->currentCompletion() == QStringLiteral("NAME"),
            "The suggestion completes to the variable name");
    require(field->owns_transient_widget(field->variable_completer()->popup()) ==
                field->completion_visible(),
            "Clicks in the open list belong to the field");
    field->insert_completion(QStringLiteral("NAME"));
    require(field->toPlainText() == QStringLiteral("Hi {!NAME!}"), "Accepting inserts the token");
    require(!field->completion_visible(), "Accepting closes the list");

    // Completing inside an existing token replaces the whole token.
    field->set_raw_text(QStringLiteral("{!NA!} x"));
    QTextCursor inside = field->textCursor();
    inside.setPosition(4);
    field->setTextCursor(inside);
    type(*field, QStringLiteral("M"));
    field->insert_completion(QStringLiteral("NAME"));
    require(field->toPlainText() == QStringLiteral("{!NAME!} x"), "An existing token is replaced, not nested");

    // New variable: stored, inserted at the cursor (replacing the selection), owner notified.
    field->set_raw_text(QStringLiteral("Guest: Nikos"));
    QTextCursor select = field->textCursor();
    select.setPosition(7);
    select.setPosition(12, QTextCursor::KeepAnchor);
    field->setTextCursor(select);
    int notified = 0;
    field->variables_changed = [&]() { ++notified; };
    require(!field->add_or_update_variable(QStringLiteral("BAD!"), QStringLiteral("x")),
            "Invalid names are rejected");
    require(field->add_or_update_variable(QStringLiteral(" GUEST "), QStringLiteral("Nikos")),
            "A new variable is added");
    require(field->toPlainText() == QStringLiteral("Guest: {!GUEST!}"), "The new token replaces the selection");
    std::string stored;
    require(fxm::variables::Store::instance().lookup("GUEST", &stored) && stored == "Nikos",
            "The new variable is stored");
    require(notified == 1, "The owner is told to persist the variables");
    require(field->add_or_update_variable(QStringLiteral("guest"), QStringLiteral("Eleni")),
            "An existing name updates its value");
    require(fxm::variables::Store::instance().all().size() == 2, "Updating does not duplicate");
    require(field->toPlainText() == QStringLiteral("Guest: {!GUEST!}{!GUEST!}"),
            "The stored name's spelling is used");
    field->variables_changed = {};
    table.setFocus(); QApplication::processEvents();
    require(field->toPlainText() == QStringLiteral("Guest: EleniEleni"),
            "At rest the new variable resolves");
    // Context menu: variable actions and the owner's actions share one menu.
    require(field->contextMenuPolicy() == Qt::DefaultContextMenu, "The field owns its context menu");
    bool owner_ran = false;
    field->extend_context_menu = [&](QMenu &menu) -> LiveTextCueField::ContextActionHandler {
        QAction *bind = menu.addAction(QStringLiteral("Bind external data"));
        return [&owner_ran, bind](QAction *chosen) { owner_ran = chosen == bind; };
    };
    QStringList entries;
    QTimer::singleShot(100, &app, [&]() {
        auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        require(menu != nullptr, "The context menu opens");
        for (QAction *action : menu->actions())
            entries << action->text();
        menu->setActiveAction(menu->actions().last());
        QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
        QApplication::sendEvent(menu, &enter);
    });
    double_click_word(*field);
    const QPoint where = field->viewport()->rect().center();
    QContextMenuEvent context(QContextMenuEvent::Mouse, where, field->viewport()->mapToGlobal(where));
    QApplication::sendEvent(field->viewport(), &context);
    QApplication::processEvents();
    require(entries.contains(QStringLiteral("Insert Variable")), "Insert Variable is offered");
    require(entries.contains(QStringLiteral("New Variable...")), "New Variable is offered");
    require(entries.contains(QStringLiteral("Bind external data")), "The owner's action is offered");
    require(owner_ran, "The owner's action runs");
    field->extend_context_menu = {};
    // Right click, delivered through the window like a real one, with the
    // dock's application-wide filter installed.
    struct OutsidePressFilter : QObject {
        bool eventFilter(QObject *watched, QEvent *event) override
        {
            if (event->type() == QEvent::MouseButtonPress)
                LiveTextCueField::release_focus_on_outside_press(watched);
            return false;
        }
    } outside_filter;
    app.installEventFilter(&outside_filter);
    table.setFocus(); QApplication::processEvents();
    field->set_raw_text(QStringLiteral("Right click here"));
    int commits = 0, session = 0;
    field->editing_finished = [&](const QString &) { ++commits; };
    field->focus_changed = [&](bool focused) { session += focused ? 1 : -1; };
    auto press = [&](Qt::MouseButton button) {
        const QPoint local = field->viewport()->rect().center();
        const QPoint global = field->viewport()->mapToGlobal(local);
        QWidget *top = field->window();
        const QPointF in_window = top->mapFromGlobal(global);
        QMouseEvent down(QEvent::MouseButtonPress, in_window, global, button, button, Qt::NoModifier);
        QApplication::sendEvent(top->windowHandle(), &down);
        QMouseEvent up(QEvent::MouseButtonRelease, in_window, global, button, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(top->windowHandle(), &up);
        QApplication::processEvents();
    };
    press(Qt::LeftButton);
    require(field->hasFocus(), "Left click focuses the field");
    commits = 0;
    QTimer::singleShot(200, &app, []() {
        if (QWidget *popup = QApplication::activePopupWidget())
            popup->close();
    });
    press(Qt::RightButton);
    require(field->hasFocus(), "Right click keeps the focus");
    require(commits == 0, "Right click does not end the edit");
    const QPoint centre = field->viewport()->rect().center();
    QContextMenuEvent menu_request(QContextMenuEvent::Mouse, centre,
                                   field->viewport()->mapToGlobal(centre));
    QTimer::singleShot(100, &app, [&]() {
        auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        require(menu != nullptr, "The menu opens after a right click");
        bool enabled = false;
        for (QAction *action : menu->actions())
            if (action->text() == QStringLiteral("New Variable..."))
                enabled = action->isEnabled();
        require(enabled, "Variable actions are enabled");
        menu->close();
    });
    QApplication::sendEvent(field->viewport(), &menu_request);
    QApplication::processEvents();
    require(field->hasFocus(), "Closing the menu keeps the focus");
    require(commits == 0, "The menu does not end the edit");
    table.setFocus(); QApplication::processEvents();
    require(session == 0, "Every focus gain is balanced by a loss");
    app.removeEventFilter(&outside_filter);
    field->editing_finished = {};
    field->focus_changed = {};
    std::cout << "Variable autocomplete, insert and new-variable flows passed\n";
    std::cout << "Cue word selection, editing, commit and hotkey/read-only guards passed\n";
}
