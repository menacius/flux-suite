#pragma once

#include "title-variables.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QFocusEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QMimeData>
#include <QPointer>
#include <QSignalBlocker>
#include <QTextCursor>
#include <QTimer>
#include <functional>

/* A cue value has two views. While it is being edited the field holds the
 * authored text, {!NAME!} tokens included; otherwise it shows each token's
 * current value in italics. Always read and write the authored text through
 * raw_text()/set_raw_text(): toPlainText() is only what is on screen. */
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

    std::function<void(const QString &)> editing_finished;
    std::function<void(bool)> focus_changed;

protected:
    void mousePressEvent(QMouseEvent *event) override
    {
        edit_focus_armed_ = true;
        // Swap before the base class places the cursor in the text.
        show_authored_text();
        QPlainTextEdit::mousePressEvent(event);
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
        if (focus_changed)
            focus_changed(true);
    }

    void keyPressEvent(QKeyEvent *event) override
    {
        if (!edit_focus_armed_) {
            if (event)
                event->ignore();
            return;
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
    }

    void focusOutEvent(QFocusEvent *event) override
    {
        const QString text = raw_text();
        edit_focus_armed_ = false;
        QPlainTextEdit::focusOutEvent(event);
        if (editing_finished)
            editing_finished(text);
        if (!showing_values_)
            show_variable_values();
        if (focus_changed) {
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
};
