#pragma once

#include <QFrame>
#include <QImage>
#include <QLayout>
#include <QList>
#include <QString>
#include <QStringList>
#include <QWidget>

class QAbstractButton;
class QButtonGroup;
class QEnterEvent;
class QFormLayout;
class QGridLayout;
class QHBoxLayout;
class QLabel;
class QListWidget;
class QMimeData;
class QToolButton;
class QVBoxLayout;

/* Left-to-right layout that wraps onto new lines, for rows of toggle buttons
 * and switches that have to survive a narrow dock. Hidden widgets take no
 * space. */
class FxmFlowLayout final : public QLayout {
public:
    explicit FxmFlowLayout(QWidget *parent = nullptr, int horizontal_spacing = 4,
                           int vertical_spacing = 4);
    ~FxmFlowLayout() override;

    void addItem(QLayoutItem *item) override;
    int count() const override;
    QLayoutItem *itemAt(int index) const override;
    QLayoutItem *takeAt(int index) override;
    Qt::Orientations expandingDirections() const override { return {}; }
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override;
    void setGeometry(const QRect &rect) override;
    QSize sizeHint() const override;
    QSize minimumSize() const override;

private:
    int arrange(const QRect &rect, bool apply) const;

    QList<QLayoutItem *> items_;
    int horizontal_spacing_ = 4;
    int vertical_spacing_ = 4;
};

/* Label/field pairs shown two per line, falling back to one per line when the
 * inspector is too narrow for both to stay readable. */
class FxmPairGrid final : public QWidget {
public:
    explicit FxmPairGrid(QWidget *parent = nullptr);
    void addPair(QWidget *label, QWidget *field);
    QSize minimumSizeHint() const override;

protected:
    void resizeEvent(QResizeEvent *event) override;

private:
    struct Pair {
        QWidget *label;
        QWidget *field;
    };
    int columnsForWidth(int width) const;
    int pairMinimumWidth() const;
    void arrange(int columns);

    QGridLayout *grid_ = nullptr;
    QList<Pair> pairs_;
    int columns_ = 0;
};

/* Preview card for every inspector control that loads a picture: a
 * checkerboard thumbnail, file name and pixel/file size. Clicking asks for a
 * new file; files of an accepted suffix can be dropped on it. */
class FxmMediaPreview final : public QWidget {
    Q_OBJECT
public:
    explicit FxmMediaPreview(QWidget *parent = nullptr);

    /* Loads and shows a still image (raster, SVG or Radiance HDR). */
    void setImageFile(const QString &path);
    /* Shows a caller-decoded picture, e.g. a video poster frame. A null image
     * shows `placeholder` until one arrives. */
    void setPicture(const QString &path, const QImage &picture,
                    const QString &detail, const QString &placeholder);
    void setEmptyText(const QString &text);
    void setAcceptedSuffixes(const QStringList &suffixes);
    QString path() const { return path_; }

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;
    /* The card fixes its own height from its width (applyHeight). Reporting
     * height-for-width as well made the enclosing form layout count its
     * hidden rows and left empty bands inside inspector sections. */
    int heightForWidth(int width) const override;

signals:
    void clicked();
    void fileDropped(const QString &path);

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragLeaveEvent(QDragLeaveEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    QString acceptedFile(const QMimeData *mime) const;
    void applyHeight();

    QString path_;
    QString detail_;
    QString placeholder_;
    QString empty_text_;
    QStringList suffixes_;
    QImage picture_;
    bool missing_ = false;
    bool hovered_ = false;
    bool drop_active_ = false;
};

/* ── Shared building blocks of the list/form style inspectors ──────
 * Layout, Auto Styling Rules and Text Animators are built from these, so
 * headings, choices, hints, lists and buttons look and behave the same. */

/* A row of mutually exclusive choices drawn as one rounded control, like the
 * alignment groups of the Character and Paragraph panels. Options show an
 * icon or a text. selected() is only emitted for user clicks. */
class FxmSegmentedControl final : public QFrame {
    Q_OBJECT
public:
    explicit FxmSegmentedControl(QWidget *parent = nullptr);

    int addOption(const QString &text, const char *icon_name,
                  const QString &tooltip);
    /* Swaps the glyph and tooltip, for choices whose meaning follows an axis. */
    void setOption(int index, const char *icon_name, const QString &tooltip);
    int currentIndex() const;
    void setCurrentIndex(int index);

signals:
    void selected(int index);

private:
    QHBoxLayout *layout_ = nullptr;
    QButtonGroup *group_ = nullptr;
};

/* Titled, collapsible block inside an inspector panel: a thin divider, a
 * caret with the title and optional action buttons on the right. The open
 * state is remembered under `persistence_key`. */
class FxmSubsection final : public QWidget {
public:
    FxmSubsection(const QString &title, const QString &persistence_key,
                  QWidget *parent = nullptr, bool expanded_by_default = true);

    QVBoxLayout *body() const { return body_layout_; }
    void addHeaderWidget(QWidget *widget);
    void setTitle(const QString &title);
    void setExpanded(bool expanded);

private:
    QToolButton *toggle_ = nullptr;
    QHBoxLayout *actions_ = nullptr;
    QWidget *body_ = nullptr;
    QVBoxLayout *body_layout_ = nullptr;
    QString persistence_key_;
};

/* 24 px inspector button. With only an icon it is square. */
QToolButton *fxm_make_tool_button(const char *icon_name, const QString &text,
                                  const QString &tooltip, QWidget *parent);
/* The one call to action of a panel, filled with the highlight color. */
void fxm_style_primary_button(QAbstractButton *button);
/* Wrapped secondary text for explanations and empty states. */
QLabel *fxm_make_inspector_hint(const QString &text, QWidget *parent);
/* Form with the label column shared by the sections of one panel. */
QFormLayout *fxm_make_inspector_form(QWidget *host);
void fxm_add_inspector_row(QFormLayout *form, const QString &label,
                           QWidget *field);
/* Rounded list used for rules, animators, properties and selectors. */
void fxm_style_inspector_list(QListWidget *list);
/* Grows the list with its rows between the two limits, so short lists do not
 * leave empty boxes behind. */
void fxm_fit_list_height(QListWidget *list, int minimum_rows, int maximum_rows);

/* Final pass over a finished inspector: lets form rows wrap and stops fields
 * from forcing the dock wider than the user made it. */
void fxm_make_inspector_responsive(QWidget *root);
