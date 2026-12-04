#pragma once

/* Font family selector: the combo keeps its editable field, but its drop-down
 * is a custom popup that groups related families under their typographic family
 * name, with expandable styles, a favourite toggle and a sample on each row,
 * favourites and variable-font filters, and an editable sample text. */

#include "fxm-modern-controls.h"
#include "title-assets.h"
#include "title-localization.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QComboBox>
#include <QFontDatabase>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHash>
#include <QKeyEvent>
#include <QLabel>
#include <QMap>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QRawFont>
#include <QScreen>
#include <QSet>
#include <QSettings>
#include <QStyledItemDelegate>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

namespace fxm_font_popup {

constexpr int kRowHeight = 30;
constexpr int kStarColumn = 34;
constexpr int kChevronColumn = 22;
constexpr int kChildIndent = 30;
constexpr int kMinSampleColumn = 180;
constexpr int kPopupWidth = 540;
constexpr int kPopupHeight = 480;

enum ItemRole {
    FamilyRole = Qt::UserRole, /* Qt family applied by this row */
    StyleRole,                 /* set on style rows only */
    VariableRole,              /* set on family rows only */
    MembersRole                /* Qt families grouped under a family row */
};

inline QSettings font_settings()
{
    return QSettings(QStringLiteral("FluxMotion"), QStringLiteral("Fonts"));
}

inline QSet<QString> load_favorites()
{
    const QStringList stored =
        font_settings().value(QStringLiteral("favorites")).toStringList();
    return QSet<QString>(stored.begin(), stored.end());
}

inline void save_favorites(const QSet<QString> &favorites)
{
    QStringList stored(favorites.begin(), favorites.end());
    stored.sort(Qt::CaseInsensitive);
    QSettings(QStringLiteral("FluxMotion"), QStringLiteral("Fonts"))
        .setValue(QStringLiteral("favorites"), stored);
}

inline QString load_sample_text()
{
    return font_settings().value(QStringLiteral("sampleText")).toString();
}

inline void save_sample_text(const QString &text)
{
    QSettings(QStringLiteral("FluxMotion"), QStringLiteral("Fonts"))
        .setValue(QStringLiteral("sampleText"), text);
}

struct FamilyInfo {
    QString group;         /* typographic family name */
    bool variable = false; /* has an OpenType 'fvar' table */
};

/* Typographic family from an OpenType 'name' table: ID 16, else ID 1. */
inline QString typographic_family(const QByteArray &table)
{
    const auto u16 = [&table](int at) {
        return (static_cast<uchar>(table[at]) << 8) |
               static_cast<uchar>(table[at + 1]);
    };
    if (table.size() < 6)
        return QString();
    const int count = u16(2);
    const int strings = u16(4);
    QString best;
    int best_score = 0;
    for (int i = 0; i < count && 6 + (i + 1) * 12 <= table.size(); ++i) {
        const int record = 6 + i * 12;
        const int platform = u16(record);
        const int language = u16(record + 4);
        const int name_id = u16(record + 6);
        const int length = u16(record + 8);
        const int offset = strings + u16(record + 10);
        if ((name_id != 1 && name_id != 16) || (platform != 0 && platform != 3) ||
            offset + length > table.size())
            continue;
        const bool english = platform == 3 && language == 0x409;
        const int score = (name_id == 16 ? 4 : 1) + (english ? 2 : 0);
        if (score <= best_score)
            continue;
        QString name;
        for (int at = offset; at + 1 < offset + length; at += 2)
            name.append(QChar(static_cast<char16_t>(u16(at))));
        if (!name.trimmed().isEmpty()) {
            best = name.trimmed();
            best_score = score;
        }
    }
    return best;
}

/* Reading the font tables loads the font, so results are cached for the life of
 * the process; only the first opening pays for it. */
inline FamilyInfo family_info(const QString &family)
{
    static QHash<QString, FamilyInfo> cache;
    const auto cached = cache.constFind(family);
    if (cached != cache.constEnd())
        return cached.value();
    FamilyInfo info;
    info.group = family;
    const QRawFont raw = QRawFont::fromFont(QFont(family));
    if (raw.isValid()) {
        const QString typographic = typographic_family(raw.fontTable("name"));
        /* A font Qt could not load comes back as a substitute; only trust a
         * name that the listed family actually extends. */
        const bool extends =
            !typographic.isEmpty() &&
            family.startsWith(typographic, Qt::CaseInsensitive) &&
            (family.size() == typographic.size() ||
             !family.at(typographic.size()).isLetterOrNumber());
        if (extends)
            info.group = family.left(typographic.size());
        if (extends || family.compare(raw.familyName(), Qt::CaseInsensitive) == 0)
            info.variable = !raw.fontTable("fvar").isEmpty();
    }
    cache.insert(family, info);
    return info;
}

inline bool is_regular_style(const QString &style)
{
    return style.compare(QStringLiteral("Regular"), Qt::CaseInsensitive) == 0 ||
           style.compare(QStringLiteral("Normal"), Qt::CaseInsensitive) == 0;
}

/* Label of a style row: what distinguishes the member family, then the style. */
inline QString variant_label(const QString &group, const QString &family,
                             const QString &style)
{
    QString suffix = family.mid(group.size()).trimmed();
    while (suffix.startsWith(QLatin1Char('-')))
        suffix = suffix.mid(1).trimmed();
    if (suffix.isEmpty())
        return style;
    if (is_regular_style(style) || suffix.contains(style, Qt::CaseInsensitive))
        return suffix;
    if (style.contains(suffix, Qt::CaseInsensitive))
        return style;
    return suffix + QLatin1Char(' ') + style;
}

/* The style to apply when a family row is chosen. */
inline QString default_style(const QString &family, const QString &preferred)
{
    const QStringList styles = QFontDatabase::styles(family);
    if (styles.contains(preferred))
        return preferred;
    for (const QString &style : styles) {
        if (is_regular_style(style))
            return style;
    }
    return styles.value(0);
}

/* Some older fonts declare each weight or width as a family of its own. Fold
 * such a name into its base when that base is itself an installed family. */
inline QString base_group(QString name, const QSet<QString> &groups)
{
    static const QSet<QString> modifiers = {
        "thin",      "extralight", "ultralight", "light",         "semilight",
        "regular",   "book",       "medium",     "semibold",      "demibold",
        "demi",      "bold",       "extrabold",  "ultrabold",     "black",
        "heavy",     "italic",     "oblique",    "condensed",     "semicondensed",
        "narrow",    "expanded",   "extended",   "extracondensed"};
    QString candidate = name;
    for (;;) {
        const int space = candidate.lastIndexOf(QLatin1Char(' '));
        if (space <= 0 || !modifiers.contains(candidate.mid(space + 1).toCaseFolded()))
            return name;
        candidate.truncate(space);
        if (groups.contains(candidate.toCaseFolded()))
            name = candidate;
    }
}

/* One top-level row per typographic family; its styles, across all of the Qt
 * families grouped under it, are child rows. */
inline void populate_tree(QTreeWidget *tree)
{
    struct Group {
        QString name;
        QStringList members;
        bool variable = false;
    };
    QMap<QString, Group> groups;
    const QStringList families = QFontDatabase::families();
    QSet<QString> declared;
    for (const QString &family : families)
        declared.insert(family_info(family).group.toCaseFolded());
    for (const QString &family : families) {
        const FamilyInfo info = family_info(family);
        const QString name = base_group(info.group, declared);
        Group &group = groups[name.toCaseFolded()];
        group.name = name;
        group.members << family;
        group.variable = group.variable || info.variable;
    }

    for (Group &group : groups) {
        /* The family named like the group, or else the shortest, leads. */
        std::stable_sort(group.members.begin(), group.members.end(),
                         [](const QString &a, const QString &b) {
                             return a.size() < b.size();
                         });
        const QString primary = group.members.first();
        if (group.members.size() == 1)
            group.name = primary;

        auto *row = new QTreeWidgetItem(tree);
        row->setText(0, group.name);
        row->setData(0, FamilyRole, primary);
        row->setData(0, VariableRole, group.variable);
        row->setData(0, MembersRole, group.members);

        QList<QTreeWidgetItem *> children;
        QSet<QString> labels;
        for (const QString &family : group.members) {
            const QStringList styles = QFontDatabase::styles(family);
            for (const QString &style : styles) {
                const QString label = variant_label(group.name, family, style);
                if (labels.contains(label.toCaseFolded()))
                    continue;
                labels.insert(label.toCaseFolded());
                auto *child = new QTreeWidgetItem();
                child->setText(0, label);
                child->setData(0, FamilyRole, family);
                child->setData(0, StyleRole, style);
                children << child;
            }
        }
        if (children.size() > 1)
            row->addChildren(children);
        else
            qDeleteAll(children);
    }
}

inline bool is_favorite_family(const QSet<QString> &favorites,
                               const QModelIndex &row)
{
    if (favorites.contains(row.data(Qt::DisplayRole).toString()))
        return true;
    const QStringList members = row.data(MembersRole).toStringList();
    return std::any_of(members.begin(), members.end(),
                       [&favorites](const QString &member) {
                           return favorites.contains(member);
                       });
}

class RowDelegate final : public QStyledItemDelegate {
public:
    RowDelegate(const QSet<QString> *favorites, const QString *sample,
                QTreeWidget *tree)
        : QStyledItemDelegate(tree), favorites_(favorites), sample_(sample),
          tree_(tree)
    {
    }

    QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override
    {
        return QSize(0, kRowHeight);
    }

    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override
    {
        const QString label = index.data(Qt::DisplayRole).toString();
        const QString family = index.data(FamilyRole).toString();
        const bool child = index.parent().isValid();
        const bool selected = option.state & QStyle::State_Selected;
        const bool hovered = option.state & QStyle::State_MouseOver;
        const QPalette &palette = option.palette;
        const QColor text = palette.color(selected ? QPalette::HighlightedText
                                                   : QPalette::Text);
        QColor muted = text;
        muted.setAlpha(150);
        const QRect row = option.rect;
        const auto icon_rect = [&row](int left, int column, int size) {
            return QRect(left + (column - size) / 2,
                         row.top() + (row.height() - size) / 2, size, size);
        };

        painter->save();
        painter->setClipRect(row);
        if (selected) {
            painter->fillRect(row, palette.color(QPalette::Highlight));
        } else if (hovered) {
            painter->fillRect(row, palette.color(QPalette::Button));
        }

        if (!child) {
            const bool favorite = is_favorite_family(*favorites_, index);
            fxm_icon(favorite ? "star-filled.svg" : "star.svg",
                     favorite ? text : muted)
                .paint(painter, icon_rect(row.left(), kStarColumn, 16));
            if (index.model()->rowCount(index) > 0)
                fxm_icon(tree_->isExpanded(index) ? "chevron-down.svg"
                                                  : "chevron-right.svg",
                         text)
                    .paint(painter, icon_rect(row.left() + kStarColumn,
                                              kChevronColumn, 16));
        }

        const int sample_width =
            std::max(kMinSampleColumn, row.width() * 42 / 100);
        const QRect sample_rect(row.right() - sample_width, row.top(),
                                sample_width - 6, row.height());
        const int name_left = row.left() + kStarColumn + kChevronColumn + 4 +
                              (child ? kChildIndent : 0);
        const bool variable = index.data(VariableRole).toBool();
        const int name_room = sample_rect.left() - name_left - 8 -
                              (variable ? 20 : 0);
        const QFontMetrics metrics(option.font);
        const QString shown = metrics.elidedText(label, Qt::ElideRight, name_room);
        painter->setPen(child && !selected ? muted : text);
        painter->setFont(option.font);
        painter->drawText(QRect(name_left, row.top(), name_room, row.height()),
                          Qt::AlignLeft | Qt::AlignVCenter, shown);
        if (variable)
            fxm_icon("variable-font.svg", muted)
                .paint(painter,
                       icon_rect(name_left + metrics.horizontalAdvance(shown) + 4,
                                 16, 14));

        QFont sample_font =
            child ? QFontDatabase::font(family,
                                        index.data(StyleRole).toString(), 12)
                  : QFont(family);
        sample_font.setPixelSize(17);
        painter->setPen(text);
        painter->setFont(sample_font);
        painter->drawText(sample_rect,
                          Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine,
                          *sample_);
        painter->restore();
    }

private:
    const QSet<QString> *favorites_;
    const QString *sample_;
    const QTreeWidget *tree_;
};

class FontTree final : public QTreeWidget {
public:
    using QTreeWidget::QTreeWidget;

    std::function<void(QTreeWidgetItem *)> toggle_favorite;
    std::function<void(QTreeWidgetItem *)> choose;

    bool is_favorite(const QSet<QString> &favorites, QTreeWidgetItem *row) const
    {
        return is_favorite_family(favorites, indexFromItem(row));
    }

protected:
    void mousePressEvent(QMouseEvent *event) override
    {
        /* Starring or expanding a family must not move the selection. */
        if (control_at(event) != Control::None) {
            event->accept();
            return;
        }
        QTreeWidget::mousePressEvent(event);
    }

    void mouseDoubleClickEvent(QMouseEvent *event) override
    {
        mousePressEvent(event);
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        QTreeWidgetItem *item = itemAt(event->position().toPoint());
        if (!item || event->button() != Qt::LeftButton) {
            QTreeWidget::mouseReleaseEvent(event);
            return;
        }
        event->accept();
        switch (control_at(event)) {
        case Control::Star:
            if (toggle_favorite)
                toggle_favorite(item);
            break;
        case Control::Chevron:
            item->setExpanded(!item->isExpanded());
            break;
        case Control::None:
            if (choose)
                choose(item);
            break;
        }
    }

    void keyPressEvent(QKeyEvent *event) override
    {
        if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) &&
            currentItem() && !currentItem()->isHidden()) {
            if (choose)
                choose(currentItem());
            return;
        }
        QTreeWidget::keyPressEvent(event);
    }

private:
    enum class Control { None, Star, Chevron };

    Control control_at(const QMouseEvent *event) const
    {
        const QPoint position = event->position().toPoint();
        QTreeWidgetItem *item = itemAt(position);
        if (!item || item->parent())
            return Control::None;
        if (position.x() < kStarColumn)
            return Control::Star;
        if (item->childCount() > 0 && position.x() < kStarColumn + kChevronColumn)
            return Control::Chevron;
        return Control::None;
    }
};

struct Filters {
    bool favorites_only = false;
    bool variable_only = false;
};

class Popup final : public QFrame {
public:
    using Chosen = std::function<void(const QString &family, const QString &style)>;

    Popup(QWidget *owner, const QString &family, const QString &style,
          Filters *filters, Chosen chosen)
        : QFrame(owner, Qt::Popup), filters_(filters),
          favorites_(load_favorites())
    {
        setObjectName(QStringLiteral("FxmFontPopup"));
        setAttribute(Qt::WA_DeleteOnClose);
        setAttribute(Qt::WA_NoMouseReplay);
        const QPalette pal = owner->palette();
        setPalette(pal);
        setStyleSheet(QStringLiteral(
            "QFrame#FxmFontPopup{background:%1;border:1px solid %2;}"
            "QTreeWidget{background:%1;border:none;outline:0;}"
            "QLabel{color:%3;background:transparent;}"
            "QComboBox{color:%3;background:%1;border:1px solid %2;"
            "border-radius:3px;padding:1px 6px;}"
            "QToolButton{background:transparent;border:1px solid transparent;"
            "border-radius:3px;}"
            "QToolButton:hover{border-color:%2;}"
            "QToolButton:checked{background:%4;border-color:%4;}")
            .arg(pal.color(QPalette::Base).name(),
                 pal.color(QPalette::Mid).name(),
                 pal.color(QPalette::Text).name(),
                 pal.color(QPalette::Highlight).name()));

        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(1, 1, 1, 1);
        layout->setSpacing(0);

        auto *bar = new QHBoxLayout();
        bar->setContentsMargins(10, 6, 10, 6);
        bar->setSpacing(6);
        bar->addWidget(new QLabel(fxm_tr("OBSTitles.FontFilterLabel"), this));
        const auto filter_button = [this, bar, &pal](const char *icon,
                                                     const QString &tip,
                                                     bool checked) {
            auto *button = new QToolButton(this);
            button->setCheckable(true);
            button->setChecked(checked);
            button->setIcon(fxm_icon(icon, pal.color(QPalette::Text)));
            button->setIconSize(QSize(16, 16));
            button->setFixedSize(26, 24);
            button->setFocusPolicy(Qt::NoFocus);
            button->setToolTip(tip);
            button->setAccessibleName(tip);
            bar->addWidget(button);
            return button;
        };
        auto *favorites_button =
            filter_button("star.svg", fxm_tr("OBSTitles.FontFavoritesOnly"),
                          filters_->favorites_only);
        favorites_button->setObjectName(QStringLiteral("FxmFontFavoritesFilter"));
        auto *variable_button =
            filter_button("variable-font.svg", fxm_tr("OBSTitles.VariableFonts"),
                          filters_->variable_only);
        variable_button->setObjectName(QStringLiteral("FxmFontVariableFilter"));
        bar->addStretch(1);

        bar->addWidget(new QLabel(fxm_tr("OBSTitles.FontSampleLabel"), this));
        auto *sample_combo = new QComboBox(this);
        sample_combo->setEditable(true);
        sample_combo->setInsertPolicy(QComboBox::NoInsert);
        sample_combo->setFixedSize(220, 24);
        sample_combo->addItems(
            {fxm_tr("OBSTitles.FontSample"), QStringLiteral("AaBbCc 123"),
             QString::fromUtf8("Αα Ββ Γγ Δδ"), QStringLiteral("0123456789"),
             QStringLiteral("The quick brown fox"),
             QString::fromUtf8("Ξεσκεπάζω την ψυχοφθόρα")});
        sample_combo->setCompleter(nullptr);
        const QString stored_sample = load_sample_text();
        sample_ = stored_sample.isEmpty() ? fxm_tr("OBSTitles.FontSample")
                                          : stored_sample;
        sample_combo->setEditText(sample_);
        bar->addWidget(sample_combo);
        layout->addLayout(bar);

        auto *separator = new QFrame(this);
        separator->setFixedHeight(1);
        separator->setStyleSheet(QStringLiteral("background:%1;")
                                     .arg(pal.color(QPalette::Mid).name()));
        layout->addWidget(separator);

        tree_ = new FontTree(this);
        tree_->setPalette(pal);
        tree_->setHeaderHidden(true);
        tree_->setRootIsDecorated(false);
        tree_->setIndentation(0);
        tree_->setExpandsOnDoubleClick(false);
        tree_->setUniformRowHeights(true);
        tree_->setMouseTracking(true);
        tree_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        tree_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        tree_->setItemDelegate(new RowDelegate(&favorites_, &sample_, tree_));
        QGuiApplication::setOverrideCursor(Qt::WaitCursor);
        populate_tree(tree_);
        QGuiApplication::restoreOverrideCursor();
        layout->addWidget(tree_, 1);

        empty_label_ = new QLabel(fxm_tr("OBSTitles.FontNoMatches"), this);
        empty_label_->setAlignment(Qt::AlignCenter);
        empty_label_->setWordWrap(true);
        empty_label_->setContentsMargins(12, 12, 12, 12);
        layout->addWidget(empty_label_, 1);

        select_current(family, style);

        tree_->toggle_favorite = [this](QTreeWidgetItem *item) {
            /* Re-read so a second open editor's favourites are not discarded. */
            favorites_ = load_favorites();
            if (tree_->is_favorite(favorites_, item)) {
                favorites_.remove(item->text(0));
                const QStringList members = item->data(0, MembersRole).toStringList();
                for (const QString &member : members)
                    favorites_.remove(member);
            } else {
                favorites_.insert(item->text(0));
            }
            save_favorites(favorites_);
            if (filters_->favorites_only)
                apply_filters();
            tree_->viewport()->update();
        };
        tree_->choose = [this, chosen, style](QTreeWidgetItem *item) {
            const QString picked = item->data(0, FamilyRole).toString();
            QString picked_style = item->data(0, StyleRole).toString();
            if (picked_style.isEmpty())
                picked_style = default_style(picked, style);
            const auto notify = chosen;
            close();
            notify(picked, picked_style);
        };

        connect(sample_combo, &QComboBox::currentTextChanged, this,
                [this](const QString &text) {
                    sample_ = text.isEmpty() ? fxm_tr("OBSTitles.FontSample") : text;
                    save_sample_text(text);
                    tree_->viewport()->update();
                });
        connect(favorites_button, &QToolButton::toggled, this, [this](bool checked) {
            filters_->favorites_only = checked;
            apply_filters();
            reveal_current();
        });
        connect(variable_button, &QToolButton::toggled, this, [this](bool checked) {
            filters_->variable_only = checked;
            apply_filters();
            reveal_current();
        });

        apply_filters();
    }

    void open_below(const QWidget *anchor)
    {
        const QPoint below = anchor->mapToGlobal(QPoint(0, anchor->height()));
        const QPoint above = anchor->mapToGlobal(QPoint(0, 0));
        QScreen *screen = QGuiApplication::screenAt(below);
        if (!screen)
            screen = anchor->screen();
        const QRect available = screen->availableGeometry();
        const int width = std::min(std::max(anchor->width(), kPopupWidth),
                                   available.width());
        int height = std::min(kPopupHeight, available.height());
        int y = below.y();
        const int room_below = available.bottom() - below.y() + 1;
        const int room_above = above.y() - available.top();
        if (height > room_below) {
            if (room_above > room_below) {
                height = std::min(height, room_above);
                y = above.y() - height;
            } else {
                height = room_below;
            }
        }
        const int x = std::clamp(below.x(), available.left(),
                                 available.right() - width + 1);
        setGeometry(x, y, width, height);
        show();
        tree_->setFocus(Qt::PopupFocusReason);
        reveal_current();
    }

private:
    /* Highlight the family in use; open its row only when the family in use is
     * one of the others grouped under it. */
    void select_current(const QString &family, const QString &style)
    {
        for (int i = 0; i < tree_->topLevelItemCount(); ++i) {
            QTreeWidgetItem *row = tree_->topLevelItem(i);
            const QStringList members = row->data(0, MembersRole).toStringList();
            if (!members.contains(family, Qt::CaseInsensitive))
                continue;
            tree_->setCurrentItem(row);
            if (family.compare(row->data(0, FamilyRole).toString(),
                               Qt::CaseInsensitive) == 0)
                return;
            for (int c = 0; c < row->childCount(); ++c) {
                QTreeWidgetItem *child = row->child(c);
                if (child->data(0, FamilyRole).toString().compare(
                        family, Qt::CaseInsensitive) == 0 &&
                    child->data(0, StyleRole).toString() == style) {
                    row->setExpanded(true);
                    tree_->setCurrentItem(child);
                    return;
                }
            }
            return;
        }
    }

    void reveal_current()
    {
        if (tree_->currentItem() && !tree_->currentItem()->isHidden())
            tree_->scrollToItem(tree_->currentItem(),
                                QAbstractItemView::PositionAtCenter);
    }

    void apply_filters()
    {
        int visible = 0;
        for (int i = 0; i < tree_->topLevelItemCount(); ++i) {
            QTreeWidgetItem *row = tree_->topLevelItem(i);
            const bool show =
                (!filters_->favorites_only ||
                 tree_->is_favorite(favorites_, row)) &&
                (!filters_->variable_only || row->data(0, VariableRole).toBool());
            row->setHidden(!show);
            if (show)
                ++visible;
        }
        tree_->setVisible(visible > 0);
        empty_label_->setVisible(visible == 0);
    }

    Filters *filters_;
    QSet<QString> favorites_;
    QString sample_;
    FontTree *tree_ = nullptr;
    QLabel *empty_label_ = nullptr;
};

} // namespace fxm_font_popup

class FxmFontComboBox : public QComboBox {
public:
    using QComboBox::QComboBox;

    /* The style selector that goes with this family selector. */
    std::function<QString()> current_style;
    std::function<void(const QString &family, const QString &style)> apply_style;

    void showPopup() override
    {
        if (popup_)
            return;
        popup_ = new fxm_font_popup::Popup(
            this, currentText(), current_style ? current_style() : QString(),
            &filters_, [this](const QString &family, const QString &style) {
                int index = findText(family, Qt::MatchFixedString);
                if (index < 0) {
                    addItem(family, family);
                    index = count() - 1;
                }
                setCurrentIndex(index);
                if (apply_style && !style.isEmpty())
                    apply_style(family, style);
            });
        popup_->open_below(this);
    }

    void hidePopup() override
    {
        if (popup_)
            popup_->close();
        QComboBox::hidePopup();
    }

private:
    QPointer<fxm_font_popup::Popup> popup_;
    fxm_font_popup::Filters filters_;
};
