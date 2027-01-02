#pragma once

/* The look of Flux Broadcaster and Flux Vision for the applications that are
 * made of Qt Widgets: Flux Motion and Flux Encoder. Colours come from
 * flux-theme-tokens.h; the measures are those of the Broadcaster's qml
 * (Theme.qml, FluxButton, FluxMenuItem, FluxSwitch, TabGroup, Panel).
 *
 * WorkspaceStyle draws what a style sheet cannot: menus and their ticks,
 * switches, tabs and combo lists. It must be the application's style and
 * workspace_stylesheet() the start of its style sheet, which must not have
 * rules for QMenu, QCheckBox and QTabBar::tab: those would replace the
 * drawing here. */

#include "flux-theme-tokens.h"

#include <QAbstractItemView>
#include <QAbstractScrollArea>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QEvent>
#include <QFont>
#include <QIcon>
#include <QLayout>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QProxyStyle>
#include <QStringList>
#include <QStyleFactory>
#include <QStyleOptionComboBox>
#include <QStyleOptionMenuItem>
#include <QStyleOptionTab>
#include <QStyledItemDelegate>
#include <QTabBar>

#include <algorithm>
#include <cstring>

namespace flux::workspace {

inline constexpr int kRadius = 6;
inline constexpr int kMenuRadius = 10;
inline constexpr int kSwitchWidth = 36;
inline constexpr int kSwitchHeight = 20;
inline constexpr int kSwitchKnob = 14;
inline constexpr int kGap = 8; /* around and between the docks */

/* The interface's font: 12 px. Systems without it use the fallback. */
inline QFont ui_font(const QString &fallback = QString())
{
    QFont font;
    QStringList families{QStringLiteral("Segoe UI Variable Text"), QStringLiteral("Segoe UI")};
    if (!fallback.isEmpty())
        families << fallback;
    font.setFamilies(families);
    font.setPointSizeF(9.0);
    font.setStyleStrategy(QFont::PreferAntialias);
    return font;
}

/* An on/off switch. `partial` is a mix of on and off. */
inline void draw_switch(QPainter &painter, const QRectF &track, const QPalette &palette, bool on, bool partial,
                        bool enabled, bool hovered)
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    if (!enabled)
        painter.setOpacity(0.45);
    const QColor accent = palette.color(QPalette::Active, QPalette::Highlight);
    QColor fill = on || partial ? accent : palette.color(QPalette::Active, QPalette::Button);
    if (partial)
        fill.setAlpha(110);
    QColor edge = on || partial ? accent : palette.color(QPalette::Active, QPalette::Light);
    if (hovered && enabled) {
        fill = fill.lighter(112);
        edge = edge.lighter(125);
    }
    painter.setPen(QPen(edge, 1.0));
    painter.setBrush(fill);
    const QRectF box = track.adjusted(0.5, 0.5, -0.5, -0.5);
    painter.drawRoundedRect(box, box.height() / 2, box.height() / 2);
    const double size = kSwitchKnob, inset = (track.height() - size) / 2;
    const double x = partial ? track.center().x() - size / 2 : on ? track.right() - size - inset : track.left() + inset;
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(0xf2, 0xf2, 0xf5));
    painter.drawEllipse(QRectF(x, track.top() + inset, size, size));
    painter.restore();
}

inline void draw_tick(QPainter &painter, const QRectF &box, const QColor &color)
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(color, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    QPainterPath path(QPointF(box.left() + box.width() * 0.2, box.top() + box.height() * 0.52));
    path.lineTo(box.left() + box.width() * 0.42, box.top() + box.height() * 0.74);
    path.lineTo(box.left() + box.width() * 0.82, box.top() + box.height() * 0.28);
    painter.drawPath(path);
    painter.restore();
}

inline void draw_cross(QPainter &painter, const QRectF &box, const QColor &color)
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(QPen(color, 1.5, Qt::SolidLine, Qt::RoundCap));
    const double inset = box.width() * 0.24;
    painter.drawLine(box.topLeft() + QPointF(inset, inset), box.bottomRight() - QPointF(inset, inset));
    painter.drawLine(box.topRight() + QPointF(-inset, inset), box.bottomLeft() + QPointF(inset, -inset));
    painter.restore();
}

/* The small filled arrow of lists and menus. */
inline void draw_arrow(QPainter &painter, const QPointF &center, bool down, const QColor &color)
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(Qt::NoPen);
    painter.setBrush(color);
    QPolygonF arrow;
    if (down)
        arrow << QPointF(-3.5, -2) << QPointF(3.5, -2) << QPointF(0, 2.5);
    else
        arrow << QPointF(-2, -3.5) << QPointF(-2, 3.5) << QPointF(2.5, 0);
    painter.drawPolygon(arrow.translated(center));
    painter.restore();
}

/* The entries of a combo box: 28 px, rounded, the chosen one on `selection`. */
class ComboItemDelegate final : public QStyledItemDelegate {
public:
    ComboItemDelegate(QComboBox *combo, const theme::Accent &accent) : QStyledItemDelegate(combo), combo_(combo), accent_(accent) {}

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        if (separator(index))
            return QSize(10, 9);
        QSize size = QStyledItemDelegate::sizeHint(option, index);
        return QSize(size.width() + 20, std::max(28, size.height()));
    }

    void paint(QPainter *painter, const QStyleOptionViewItem &given, const QModelIndex &index) const override
    {
        painter->save();
        if (separator(index)) {
            painter->fillRect(QRect(given.rect.left() + 4, given.rect.center().y(), given.rect.width() - 8, 1),
                              color("@border"));
            painter->restore();
            return;
        }
        QStyleOptionViewItem option = given;
        initStyleOption(&option, index);
        const bool enabled = option.state & QStyle::State_Enabled;
        const bool current = index.row() == combo_->currentIndex();
        const bool pointed = option.state & (QStyle::State_Selected | QStyle::State_MouseOver);
        painter->setRenderHint(QPainter::Antialiasing, true);
        if (enabled && (pointed || current)) {
            painter->setPen(Qt::NoPen);
            painter->setBrush(color(pointed ? "@hover" : "@selection"));
            painter->drawRoundedRect(option.rect, kRadius, kRadius);
        }
        QRect text = option.rect.adjusted(8, 0, -8, 0);
        if (!option.icon.isNull()) {
            const QSize size = option.decorationSize;
            option.icon.paint(painter, QRect(text.left(), text.center().y() - size.height() / 2 + 1, size.width(), size.height()),
                              Qt::AlignCenter, enabled ? QIcon::Normal : QIcon::Disabled);
            text.setLeft(text.left() + size.width() + 8);
        }
        painter->setFont(option.font);
        const QVariant own = index.data(Qt::ForegroundRole);
        painter->setPen(!enabled ? color("@disabled") : current ? color("@accent_text")
                        : own.canConvert<QBrush>() ? qvariant_cast<QBrush>(own).color() : color("@text"));
        painter->drawText(text, Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine,
                          option.fontMetrics.elidedText(option.text, Qt::ElideRight, text.width()));
        painter->restore();
    }

private:
    static bool separator(const QModelIndex &index)
    {
        return index.data(Qt::AccessibleDescriptionRole).toString() == QLatin1String("separator");
    }
    QColor color(const char *name) const { return theme::workspace_color(name, accent_); }

    QComboBox *combo_;
    theme::Accent accent_;
};

/* The arrow at the end of a combo box: a style sheet can only take it from a
 * file. Flux Motion's own fields bring theirs (fxmComboCaretOverlay). */
class ComboArrow final : public QWidget {
public:
    explicit ComboArrow(QComboBox *combo) : QWidget(combo), combo_(combo)
    {
        setObjectName(QStringLiteral("FluxComboArrow"));
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
        combo->installEventFilter(this);
        place();
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() == QEvent::Resize || event->type() == QEvent::Show || event->type() == QEvent::EnabledChange)
            place();
        return QWidget::eventFilter(watched, event);
    }
    void paintEvent(QPaintEvent *) override
    {
        if (combo_->findChild<QWidget *>(QStringLiteral("fxmComboCaretOverlay"), Qt::FindDirectChildrenOnly))
            return;
        QPainter painter(this);
        QColor color = combo_->palette().color(combo_->isEnabled() ? QPalette::Active : QPalette::Disabled, QPalette::Text);
        color.setAlpha(170);
        draw_arrow(painter, QRectF(rect()).center(), true, color);
    }

private:
    void place()
    {
        const int width = std::min(20, combo_->width());
        setGeometry(combo_->layoutDirection() == Qt::RightToLeft ? 1 : combo_->width() - width - 1, 1, width,
                    std::max(1, combo_->height() - 2));
        raise();
        show();
        update();
    }
    QComboBox *combo_;
};

class WorkspaceStyle : public QProxyStyle {
public:
    explicit WorkspaceStyle(const theme::Accent &accent)
        : QProxyStyle(QStyleFactory::create(QStringLiteral("Fusion"))), accent_(accent)
    {
        active_ = true;
    }

    /* Whether the program has this style. QApplication::style() cannot tell:
     * with a style sheet it is a wrapper of Qt's own. */
    static bool in_use() { return active_; }

    QColor color(const char *name) const { return theme::workspace_color(name, accent_); }

    void polish(QWidget *widget) override
    {
        QProxyStyle::polish(widget);
        const bool list = widget->inherits("QComboBoxPrivateContainer");
        if (qobject_cast<QMenu *>(widget) || list) {
            /* Round corners: the window itself must not be seen. */
            if (!widget->testAttribute(Qt::WA_WState_Created)) {
                widget->setWindowFlag(Qt::FramelessWindowHint, true);
                widget->setWindowFlag(Qt::NoDropShadowWindowHint, true);
                widget->setAttribute(Qt::WA_TranslucentBackground, true);
            }
            if (list && widget->layout())
                widget->layout()->setContentsMargins(4, 4, 4, 4);
        } else if (auto *combo = qobject_cast<QComboBox *>(widget)) {
            if (!combo->findChild<QWidget *>(QStringLiteral("FluxComboArrow"), Qt::FindDirectChildrenOnly))
                new ComboArrow(combo);
            const char *name = combo->itemDelegate() ? combo->itemDelegate()->metaObject()->className() : "";
            if (!std::strcmp(name, "QComboBoxDelegate") || !std::strcmp(name, "QComboMenuDelegate"))
                combo->setItemDelegate(new ComboItemDelegate(combo, accent_));
        } else if (qobject_cast<QTabBar *>(widget) || qobject_cast<QCheckBox *>(widget)) {
            widget->setAttribute(Qt::WA_Hover, true);
        }
    }

    int styleHint(StyleHint hint, const QStyleOption *option, const QWidget *widget, QStyleHintReturn *data) const override
    {
        switch (hint) {
        case SH_ComboBox_Popup: return 0;
        case SH_Menu_SubMenuPopupDelay: return 120;
        case SH_TabBar_ElideMode: return Qt::ElideNone;
        case SH_Menu_Mask: return 0;
        /* Cancel, and at the end what the window is for. */
        case SH_DialogButtonLayout: return QDialogButtonBox::GnomeLayout;
        case SH_DialogButtonBox_ButtonsHaveIcons: return 0;
        case SH_Menu_SupportsSections: return 1;
        default: return QProxyStyle::styleHint(hint, option, widget, data);
        }
    }

    int pixelMetric(PixelMetric metric, const QStyleOption *option, const QWidget *widget) const override
    {
        const bool items = qobject_cast<const QAbstractItemView *>(widget) != nullptr;
        switch (metric) {
        case PM_IndicatorWidth: return items ? 16 : kSwitchWidth;
        case PM_IndicatorHeight: return items ? 16 : kSwitchHeight;
        case PM_ExclusiveIndicatorWidth:
        case PM_ExclusiveIndicatorHeight: return 16;
        case PM_CheckBoxLabelSpacing:
        case PM_RadioButtonLabelSpacing: return 9;
        case PM_MenuPanelWidth: return 0;
        case PM_MenuHMargin:
        case PM_MenuVMargin: return 6;
        case PM_SubMenuOverlap: return -2;
        case PM_DockWidgetSeparatorExtent: return kGap;
        case PM_DockWidgetFrameWidth: return 0;
        case PM_TabBarScrollButtonWidth: return 18;
        case PM_TabBarTabShiftVertical:
        case PM_TabBarTabShiftHorizontal:
        case PM_TabBarBaseOverlap: return 0;
        case PM_TabBarIconSize:
        case PM_SmallIconSize: return 16;
        default: return QProxyStyle::pixelMetric(metric, option, widget);
        }
    }

    /* A switch is at the end of its row, its name at the start. */
    QRect subElementRect(SubElement element, const QStyleOption *option, const QWidget *widget) const override
    {
        if (element == SE_CheckBoxIndicator || element == SE_CheckBoxContents || element == SE_CheckBoxClickRect) {
            const auto *box = qobject_cast<const QCheckBox *>(widget);
            if (box && (!box->text().isEmpty() || !box->icon().isNull())) {
                if (element == SE_CheckBoxClickRect)
                    return option->rect;
                const QRect place = element == SE_CheckBoxIndicator
                    ? QRect(option->rect.right() - kSwitchWidth + 1, option->rect.center().y() - kSwitchHeight / 2 + 1,
                            kSwitchWidth, kSwitchHeight)
                    : option->rect.adjusted(0, 0, -kSwitchWidth - 9, 0);
                return visualRect(option->direction, option->rect, place);
            }
        }
        return QProxyStyle::subElementRect(element, option, widget);
    }

    QSize sizeFromContents(ContentsType type, const QStyleOption *option, const QSize &contents,
                           const QWidget *widget) const override
    {
        if (type == CT_MenuItem) {
            if (const auto *item = qstyleoption_cast<const QStyleOptionMenuItem *>(option)) {
                if (item->menuItemType == QStyleOptionMenuItem::Separator)
                    return item->text.isEmpty() ? QSize(contents.width(), 9) : QSize(contents.width(), 28);
                const QFontMetrics metrics(item->font);
                const QStringList parts = item->text.split(QLatin1Char('\t'));
                int width = 8 + 16 + 8 + metrics.horizontalAdvance(label(parts.value(0))) + 8 + 24;
                if (!parts.value(1).isEmpty())
                    width += 24 + item->reservedShortcutWidth;
                if (item->checkType != QStyleOptionMenuItem::NotCheckable || item->menuItemType == QStyleOptionMenuItem::SubMenu)
                    width += 22;
                return QSize(std::max(width, 150), 30);
            }
        } else if (type == CT_TabBarTab) {
            if (const auto *tab = qstyleoption_cast<const QStyleOptionTab *>(option); tab && flat(tab)) {
                int width = 20 + bold_metrics(widget).size(Qt::TextShowMnemonic, tab->text).width();
                if (!tab->icon.isNull())
                    width += 16 + 6;
                for (const QSize &side : {tab->leftButtonSize, tab->rightButtonSize})
                    if (!side.isEmpty())
                        width += side.width() + 4;
                return QSize(width + 2, 30);
            }
        }
        return QProxyStyle::sizeFromContents(type, option, contents, widget);
    }

    void drawPrimitive(PrimitiveElement element, const QStyleOption *option, QPainter *painter,
                       const QWidget *widget) const override
    {
        switch (element) {
        case PE_IndicatorCheckBox:
            draw_switch(*painter, QRectF(option->rect), option->palette, option->state & State_On,
                        option->state & State_NoChange, option->state & State_Enabled, option->state & State_MouseOver);
            return;
        case PE_IndicatorItemViewItemCheck:
        case PE_IndicatorRadioButton: {
            const bool round = element == PE_IndicatorRadioButton;
            const bool on = option->state & State_On, part = option->state & State_NoChange;
            painter->save();
            painter->setRenderHint(QPainter::Antialiasing, true);
            if (!(option->state & State_Enabled))
                painter->setOpacity(0.5);
            const QRectF box = QRectF(option->rect.center() - QPoint(7, 7), QSizeF(15, 15)).adjusted(0.5, 0.5, -0.5, -0.5);
            painter->setPen(color(on || part ? "@accent" : "@border_strong"));
            painter->setBrush(color(on || part ? "@accent" : "@input"));
            painter->drawRoundedRect(box, round ? 7 : 4, round ? 7 : 4);
            if (on && round) {
                painter->setPen(Qt::NoPen);
                painter->setBrush(Qt::white);
                painter->drawEllipse(box.center(), 2.6, 2.6);
            } else if (on) {
                draw_tick(*painter, box, Qt::white);
            } else if (part) {
                painter->fillRect(QRectF(box.left() + 3.5, box.center().y() - 0.8, box.width() - 7, 1.6), Qt::white);
            }
            painter->restore();
            return;
        }
        case PE_PanelMenu:
            popup_panel(painter, option->rect);
            return;
        case PE_FrameMenu:
        case PE_FrameTabBarBase:
        case PE_FrameFocusRect:
        case PE_FrameDockWidget:
            return;
        case PE_IndicatorDockWidgetResizeHandle: {
            if (!(option->state & State_MouseOver))
                return;
            /* Between the docks: a thin line, only under the pointer. */
            painter->save();
            painter->setRenderHint(QPainter::Antialiasing, true);
            painter->setPen(Qt::NoPen);
            painter->setBrush(color("@accent"));
            QRectF line = option->rect;
            if (option->rect.width() < option->rect.height())
                line = QRectF(line.center().x() - 1, line.top() + 8, 2, line.height() - 16);
            else
                line = QRectF(line.left() + 8, line.center().y() - 1, line.width() - 16, 2);
            painter->drawRoundedRect(line, 1, 1);
            painter->restore();
            return;
        }
        default:
            QProxyStyle::drawPrimitive(element, option, painter, widget);
        }
    }

    void drawControl(ControlElement element, const QStyleOption *option, QPainter *painter,
                     const QWidget *widget) const override
    {
        switch (element) {
        case CE_MenuEmptyArea:
        case CE_MenuVMargin:
        case CE_MenuHMargin:
        case CE_MenuTearoff:
        case CE_MenuScroller:
            if (element != CE_MenuScroller)
                return;
            break;
        case CE_MenuItem:
            if (const auto *item = qstyleoption_cast<const QStyleOptionMenuItem *>(option)) {
                menu_item(item, painter);
                return;
            }
            break;
        case CE_CheckBox:
            /* Fusion would use its own places, not those of subElementRect. */
            if (const auto *button = qstyleoption_cast<const QStyleOptionButton *>(option)) {
                QStyleOptionButton part = *button;
                part.rect = subElementRect(SE_CheckBoxIndicator, option, widget);
                drawPrimitive(PE_IndicatorCheckBox, &part, painter, widget);
                if (!button->text.isEmpty() || !button->icon.isNull()) {
                    part.rect = subElementRect(SE_CheckBoxContents, option, widget);
                    QProxyStyle::drawControl(CE_CheckBoxLabel, &part, painter, widget);
                }
                return;
            }
            break;
        case CE_ShapedFrame:
            if (widget && widget->inherits("QComboBoxPrivateContainer")) {
                popup_panel(painter, option->rect);
                return;
            }
            break;
        case CE_TabBarTab:
            if (const auto *tab = qstyleoption_cast<const QStyleOptionTab *>(option); tab && flat(tab)) {
                tab_item(tab, painter, widget);
                return;
            }
            break;
        default: break;
        }
        QProxyStyle::drawControl(element, option, painter, widget);
    }

    QIcon standardIcon(StandardPixmap standard, const QStyleOption *option, const QWidget *widget) const override
    {
        if (standard == SP_TitleBarCloseButton || standard == SP_DockWidgetCloseButton || standard == SP_LineEditClearButton) {
            QIcon icon;
            for (const double ratio : {1.0, 1.5, 2.0}) {
                QPixmap pixmap(QSize(16, 16) * ratio);
                pixmap.fill(Qt::transparent);
                pixmap.setDevicePixelRatio(ratio);
                QPainter painter(&pixmap);
                draw_cross(painter, QRectF(0, 0, 16, 16), color("@muted"));
                painter.end();
                icon.addPixmap(pixmap);
            }
            return icon;
        }
        return QProxyStyle::standardIcon(standard, option, widget);
    }

private:
    static bool flat(const QStyleOptionTab *tab)
    {
        return tab->shape == QTabBar::RoundedNorth || tab->shape == QTabBar::RoundedSouth;
    }
    static QFontMetrics bold_metrics(const QWidget *widget)
    {
        QFont font = widget ? widget->font() : QFont();
        font.setWeight(QFont::DemiBold);
        return QFontMetrics(font);
    }
    static QString label(QString text)
    {
        /* Without the mark of the letter that picks it. */
        QString shown;
        for (int i = 0; i < text.size(); ++i) {
            if (text[i] == QLatin1Char('&') && i + 1 < text.size())
                ++i;
            else if (text[i] == QLatin1Char('&'))
                break;
            shown += text[i];
        }
        return shown;
    }

    void popup_panel(QPainter *painter, const QRect &rect) const
    {
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->setPen(color("@border_strong"));
        painter->setBrush(color("@raised"));
        painter->drawRoundedRect(QRectF(rect).adjusted(0.5, 0.5, -0.5, -0.5), kMenuRadius, kMenuRadius);
        painter->restore();
    }

    void menu_item(const QStyleOptionMenuItem *item, QPainter *painter) const
    {
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        const QRect rect = item->rect;
        if (item->menuItemType == QStyleOptionMenuItem::Separator && !item->text.isEmpty()) {
            /* The name of a part of the menu. */
            QFont font = item->font;
            font.setPixelSize(11);
            font.setWeight(QFont::Bold);
            painter->setFont(font);
            painter->setPen(color("@muted"));
            painter->drawText(rect.adjusted(8, 4, -8, 0), Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine, item->text.toUpper());
            painter->restore();
            return;
        }
        if (item->menuItemType == QStyleOptionMenuItem::Separator) {
            painter->fillRect(QRect(rect.left() + 4, rect.center().y(), rect.width() - 8, 1), color("@border"));
            painter->restore();
            return;
        }
        const bool enabled = item->state & State_Enabled;
        const bool pointed = enabled && (item->state & State_Selected);
        if (pointed) {
            painter->setPen(Qt::NoPen);
            painter->setBrush(color("@hover"));
            painter->drawRoundedRect(rect, kRadius, kRadius);
        }
        const QColor text = color(!enabled ? "@disabled" : pointed ? "@bright" : "@text");
        if (!item->icon.isNull()) {
            painter->setOpacity(pointed || !enabled ? 1.0 : 0.75);
            item->icon.paint(painter, QRect(rect.left() + 8, rect.center().y() - 7, 16, 16), Qt::AlignCenter,
                             enabled ? QIcon::Normal : QIcon::Disabled);
            painter->setOpacity(1.0);
        }
        int right = rect.right() - 8;
        const QRectF mark(right - 14, rect.center().y() - 6, 14, 14);
        const bool marked = item->menuItemType == QStyleOptionMenuItem::SubMenu || item->checkType != QStyleOptionMenuItem::NotCheckable;
        if (item->menuItemType == QStyleOptionMenuItem::SubMenu)
            draw_arrow(*painter, mark.center(), false, color(enabled ? "@muted" : "@disabled"));
        else if (item->checkType != QStyleOptionMenuItem::NotCheckable && item->checked)
            draw_tick(*painter, mark, color(enabled ? "@accent_text" : "@disabled"));
        if (marked)
            right -= 22;
        painter->setFont(item->font);
        const QStringList parts = item->text.split(QLatin1Char('\t'));
        const QRect area(rect.left() + 32, rect.top(), right - rect.left() - 32, rect.height());
        if (!parts.value(1).isEmpty()) {
            painter->setPen(color(enabled ? "@muted" : "@disabled"));
            painter->drawText(area, Qt::AlignVCenter | Qt::AlignRight | Qt::TextSingleLine, parts.value(1));
        }
        painter->setPen(text);
        painter->drawText(area, Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine, label(parts.value(0)));
        painter->restore();
    }

    void tab_item(const QStyleOptionTab *tab, QPainter *painter, const QWidget *widget) const
    {
        const bool active = tab->state & State_Selected, enabled = tab->state & State_Enabled;
        const bool pointed = enabled && (tab->state & State_MouseOver);
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        const QRect box = tab->rect.adjusted(0, 2, -2, -2);
        if (active || pointed) {
            painter->setPen(Qt::NoPen);
            painter->setBrush(active ? color("@window") : color("@hover"));
            painter->drawRoundedRect(box, 4, 4);
        }
        if (active) {
            painter->setPen(Qt::NoPen);
            painter->setBrush(color("@accent"));
            painter->drawRoundedRect(QRectF(box.left() + 4, box.bottom() - 1, box.width() - 8, 2), 1, 1);
        }
        QRect text = box.adjusted(10, 0, -10, 0);
        if (!tab->leftButtonSize.isEmpty())
            text.setLeft(text.left() + tab->leftButtonSize.width() + 4);
        if (!tab->rightButtonSize.isEmpty())
            text.setRight(text.right() - tab->rightButtonSize.width() - 4);
        if (!tab->icon.isNull()) {
            tab->icon.paint(painter, QRect(text.left(), text.center().y() - 7, 16, 16), Qt::AlignCenter,
                            enabled ? QIcon::Normal : QIcon::Disabled, active ? QIcon::On : QIcon::Off);
            text.setLeft(text.left() + 22);
        }
        QFont font = widget ? widget->font() : painter->font();
        font.setWeight(active ? QFont::DemiBold : QFont::Normal);
        painter->setFont(font);
        painter->setPen(color(!enabled ? "@disabled" : active ? "@bright" : "@text"));
        painter->drawText(text, Qt::AlignVCenter | Qt::AlignLeft | Qt::TextShowMnemonic | Qt::TextSingleLine,
                          QFontMetrics(font).elidedText(tab->text, Qt::ElideRight, text.width() + 2));
        painter->restore();
    }

    static inline bool active_ = false;
    theme::Accent accent_;
};

/* The rules both applications have. Parts that are not of Qt say what they
 * are through the property fluxRole. */
inline QString workspace_stylesheet()
{
    return QStringLiteral(R"(
QMainWindow { background: @gutter; }
QDialog { background: @window; }
QSplitter::handle { background: @gutter; }
QSplitter::handle:hover { background: @accent; }

QMenuBar { background: transparent; border: none; padding: 0; }
QMenuBar::item { background: transparent; padding: 6px 10px; margin: 0; border-radius: 4px; }
QMenuBar::item:selected, QMenuBar::item:pressed { background: @hover; color: @bright; }

QTabWidget::pane { border: none; border-top: 1px solid @border; }
QTabBar { background: transparent; }
QTabBar QToolButton { background: @button; border: none; border-radius: 4px; padding: 0; margin: 2px 0; }
QTabBar QToolButton:hover { background: @hover; }

QToolBar { background: @window; border: none; spacing: 2px; padding: 2px 4px; }
QToolBar::separator:horizontal { background: @border; width: 1px; margin: 6px 4px; }
QToolBar::separator:vertical { background: @border; height: 1px; margin: 4px 6px; }

QPushButton, QToolButton {
    background: @button; border: 1px solid transparent; border-radius: 6px; padding: 5px 12px;
}
QPushButton { font-weight: 600; }
/* Tool buttons are mostly icons: side padding would shrink the glyph. */
QToolButton { padding: 3px; }
QPushButton:hover, QToolButton:hover { background: @hover; }
QPushButton:pressed, QToolButton:pressed { background: @border; }
QPushButton:focus { border-color: @border_strong; }
QPushButton:checked, QToolButton:checked { background: @selection; border-color: @accent; color: @bright; }
QPushButton:disabled, QToolButton:disabled { color: @disabled; }
QPushButton:default, QPushButton[fluxRole="primary"] { background: @accent; color: white; }
QPushButton:default:hover, QPushButton[fluxRole="primary"]:hover { background: @accent_hover; }
QPushButton:default:pressed, QPushButton[fluxRole="primary"]:pressed { background: @accent_pressed; }
QPushButton:default:disabled, QPushButton[fluxRole="primary"]:disabled { background: @selection_dim; color: @disabled; }
QPushButton[fluxRole="danger"] { background: @danger; color: white; }
QPushButton[fluxRole="danger"]:hover { background: @danger_hover; }
QPushButton[fluxRole="danger"]:pressed { background: @danger_pressed; }
/* One of several: the picked one stands out. */
QPushButton[fluxRole="choice"] { font-weight: 400; min-width: 0; }
QPushButton[fluxRole="choice"]:checked:disabled { background: @selection_dim; border-color: @border_strong; }

QLineEdit, QPlainTextEdit, QTextEdit, QComboBox, QSpinBox, QDoubleSpinBox, QDateTimeEdit {
    background: @input; border: 1px solid @border; border-radius: 4px; padding: 5px 8px;
    selection-background-color: @accent; selection-color: white;
}
QComboBox { border-radius: 6px; padding: 5px 22px 5px 8px; }
QComboBox:editable { border-radius: 4px; }
QLineEdit:hover, QPlainTextEdit:hover, QTextEdit:hover, QComboBox:hover,
QSpinBox:hover, QDoubleSpinBox:hover, QDateTimeEdit:hover { border-color: @border_strong; }
QLineEdit:focus, QPlainTextEdit:focus, QTextEdit:focus, QComboBox:focus,
QSpinBox:focus, QDoubleSpinBox:focus, QDateTimeEdit:focus { border-color: @accent; }
QLineEdit:disabled, QComboBox:disabled, QSpinBox:disabled, QDoubleSpinBox:disabled { color: @disabled; }
QComboBox QLineEdit, QAbstractSpinBox QLineEdit { background: transparent; border: none; padding: 0; }
QComboBox::drop-down { border: none; background: transparent; width: 20px; }
QComboBox::down-arrow { image: none; width: 0; height: 0; }
/* Numbers change with the wheel and the arrow keys, as in the Broadcaster. */
QSpinBox::up-button, QSpinBox::down-button, QDoubleSpinBox::up-button, QDoubleSpinBox::down-button {
    width: 0; border: none;
}
QComboBox QAbstractItemView { background: @raised; border: none; outline: none; padding: 0; }

QListView, QTreeView, QTableView {
    background: @input; alternate-background-color: @input_alt; border: 1px solid @border;
    border-radius: 6px; outline: none;
}
QListView::item:hover, QTreeView::item:hover { background: @raised; }
QListView::item:selected, QTreeView::item:selected, QTableView::item:selected { background: @selection; color: @bright; }
QHeaderView { background: @window; }
QHeaderView::section {
    background: @window; color: @muted; border: none; font-size: 11px;
    border-right: 1px solid @border; border-bottom: 1px solid @border; padding: 5px 8px;
}

QGroupBox { border: none; border-top: 1px solid @border; border-radius: 0; margin-top: 18px; padding-top: 8px; font-weight: 600; }
QGroupBox::title { subcontrol-origin: margin; left: 0; top: 2px; padding: 0 6px 0 0; color: @muted; }

QSlider::groove:horizontal { height: 3px; background: @border; border-radius: 1px; }
QSlider::sub-page:horizontal { height: 3px; background: @accent; border-radius: 1px; }
QSlider::handle:horizontal { width: 12px; margin: -5px 0 -4px 0; background: @bright; border-radius: 6px; }
QSlider::sub-page:horizontal:disabled { background: @border_strong; }
QSlider::handle:horizontal:disabled { background: @disabled; }

QProgressBar { background: @input; border: 1px solid @border; border-radius: 4px; text-align: center; font-size: 11px; }
QProgressBar::chunk { background: @accent; border-radius: 3px; }

QScrollBar:vertical { background: transparent; border: none; width: 8px; margin: 0; }
QScrollBar:horizontal { background: transparent; border: none; height: 8px; margin: 0; }
QScrollBar::handle:vertical { background: @border_strong; min-height: 28px; border-radius: 3px; margin: 1px; }
QScrollBar::handle:horizontal { background: @border_strong; min-width: 28px; border-radius: 3px; margin: 1px; }
QScrollBar::handle:vertical:hover, QScrollBar::handle:horizontal:hover { background: @scroll_hover; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }

QStatusBar { background: @window; color: @muted; border-top: 1px solid @border; font-size: 11px; }
QStatusBar::item { border: none; }
QStatusBar QLabel { color: @muted; background: transparent; font-size: 11px; padding: 0 4px; }
QStatusBar QLabel[fluxRole="lead"] {
    color: @accent_text; font-weight: 700; font-family: "Cascadia Mono", "Consolas", "DejaVu Sans Mono", monospace;
}
QToolTip { color: @bright; background: @raised; border: 1px solid @border_strong; padding: 4px 6px; }

QLabel[fluxRole="brand"] { color: @bright; font-size: 15px; font-weight: 700; background: transparent; }
QLabel[fluxRole="title"] { color: @bright; font-size: 15px; font-weight: 600; background: transparent; }
QLabel[fluxRole="heading"] { color: @muted; font-size: 11px; font-weight: 700; background: transparent; }
QLabel[fluxRole="hint"] { color: @muted; font-size: 11px; font-weight: 400; background: transparent; }
QFrame[fluxRole="rule"] { background: @border; border: none; }

/* Buttons that are only their icon until the pointer is over them. */
QToolButton[fluxRole="icon"] { background: transparent; }
QToolButton[fluxRole="icon"]:hover { background: @hover; }
QToolButton[fluxRole="icon"]:pressed { background: @border; }
QToolButton[fluxRole="icon"]:checked { background: @selection; border-color: @accent; }
QToolButton[fluxRole="icon"]:disabled { background: transparent; }
QToolButton[fluxRole="icon"]::menu-indicator { image: none; width: 0; }
QPushButton::menu-indicator { image: none; width: 0; }

/* A window of settings: the pages at the side. */
QWidget#FluxSettingsSide { background: @gutter; }
QListWidget#FluxSettingsPages { background: transparent; border: none; }
QListWidget#FluxSettingsPages::item { border-radius: 6px; padding-left: 8px; margin: 1px 0; color: @text; }
QListWidget#FluxSettingsPages::item:hover { background: @hover; }
QListWidget#FluxSettingsPages::item:selected { background: @selection; color: @bright; }
QScrollArea[fluxRole="page"], QScrollArea[fluxRole="page"] > QWidget > QWidget { background: transparent; border: none; }
)");
}

} // namespace flux::workspace
