#pragma once

#include <QApplication>
#include "title-assets.h"
#include "title-localization.h"
#include <QAction>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QPointer>
#include <QPushButton>
#include <QTimer>
#include <cstring>
#include <obs.h>

// OBS exposes button properties as individual form rows. Keep those native
// buttons and their callbacks, but present this pair together in the Qt view.
// The same app-wide filter also brands Flux Motion sources where OBS has no
// API for a custom icon: the Sources list, the Add Source menu and the
// source Properties window.
class SourceSettingsButtonsLayout final : public QObject {
public:
    static constexpr const char *cue_tooltip = "Flux Motion: Cue this source.";
    static constexpr const char *uncue_tooltip = "Flux Motion: Uncue this source.";
    static constexpr const char *source_id = "flux_motion_source";

    explicit SourceSettingsButtonsLayout(QObject *parent = nullptr) : QObject(parent)
    { if (qApp) qApp->installEventFilter(this); }
    ~SourceSettingsButtonsLayout() override
    { if (qApp) qApp->removeEventFilter(this); }

    static bool is_flux_source_id(const QString &id)
    {
        return id == QLatin1String(source_id);
    }

    static const QIcon &glyph()
    {
        static const QIcon icon = fxm_brand_glyph_icon();
        return icon;
    }

    static void add_header(QWidget *parent, QFormLayout *form)
    {
        static const char *header_name = "fluxMotionPropertiesHeader";
        if (parent->findChild<QWidget *>(QLatin1String(header_name),
                                         Qt::FindDirectChildrenOnly))
            return;
        auto *header = new QWidget(parent);
        header->setObjectName(QLatin1String(header_name));
        auto *row = new QHBoxLayout(header);
        row->setContentsMargins(0, 2, 0, 6);
        row->setSpacing(8);
        auto *icon = new QLabel(header);
        icon->setPixmap(glyph().pixmap(QSize(22, 22), parent->devicePixelRatioF()));
        icon->setFixedSize(22, 22);
        auto *title = new QLabel(QStringLiteral("Flux Motion"), header);
        QFont font = title->font();
        font.setBold(true);
        font.setPointSizeF(font.pointSizeF() * 1.15);
        title->setFont(font);
        row->addWidget(icon);
        row->addWidget(title);
        row->addStretch();
        form->insertRow(0, header);
    }

    static void arrange(QWidget *parent)
    {
        if (!parent) return;
        auto *form = qobject_cast<QFormLayout *>(parent->layout());
        if (!form) return;
        QPushButton *cue = nullptr, *uncue = nullptr;
        for (auto *button : parent->findChildren<QPushButton *>(QString(), Qt::FindDirectChildrenOnly)) {
            if (button->toolTip() == QString::fromUtf8(cue_tooltip)) cue = button;
            if (button->toolTip() == QString::fromUtf8(uncue_tooltip)) uncue = button;
        }
        if (!cue && !uncue) return;

        add_header(parent, form);
        if (QWidget *window = parent->window())
            window->setWindowIcon(glyph());

        if (!cue || !uncue) return;
        int cue_row = -1, uncue_row = -1;
        QFormLayout::ItemRole role;
        form->getWidgetPosition(cue, &cue_row, &role);
        form->getWidgetPosition(uncue, &uncue_row, &role);
        if (cue_row < 0 || uncue_row != cue_row + 1) return;

        const auto second = form->takeRow(uncue);
        const auto first = form->takeRow(cue);
        delete first.labelItem; delete first.fieldItem;
        delete second.labelItem; delete second.fieldItem;
        auto *row = new QWidget(parent);
        row->setObjectName(QStringLiteral("fluxMotionSettingsButtons"));
        auto *buttons = new QHBoxLayout(row);
        buttons->setContentsMargins(0, 0, 0, 0);
        buttons->addWidget(cue);
        buttons->addWidget(uncue);
        buttons->addStretch();
        auto *label = new QLabel(fxm_tr("OBSTitles.SettingsButtons"), parent);
        label->setBuddy(cue);
        label->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        form->insertRow(cue_row, label, row);
    }

    // OBS's SourceTreeItem has an icon label (shown when "Show source icons"
    // is on) and an OBSSourceLabel holding the source name, which is unique.
    static void brand_source_tree_item(QWidget *item)
    {
        if (!item) return;
        QLabel *icon_label = nullptr;
        QString name;
        for (auto *label : item->findChildren<QLabel *>()) {
            if (std::strcmp(label->metaObject()->className(), "OBSSourceLabel") == 0) {
                name = label->text();
                continue;
            }
            if (label->property("class").toString().contains(QLatin1String("source-icon")) ||
                (!icon_label && label->text().isEmpty() && !label->pixmap().isNull()))
                icon_label = label;
        }
        if (!icon_label || name.isEmpty()) return;

        obs_source_t *source = obs_get_source_by_name(name.toUtf8().constData());
        if (!source) return;
        const char *id = obs_source_get_unversioned_id(source);
        const bool flux = id && is_flux_source_id(QString::fromUtf8(id));
        obs_source_release(source);
        if (!flux) return;

        const QSize size = icon_label->pixmap().isNull()
            ? QSize(16, 16)
            : icon_label->pixmap().deviceIndependentSize().toSize();
        icon_label->setPixmap(glyph().pixmap(size.isEmpty() ? QSize(16, 16) : size,
                                             icon_label->devicePixelRatioF()));
    }

    static void brand_menu(QMenu *menu)
    {
        if (!menu) return;
        for (QAction *action : menu->actions())
            if (is_flux_source_id(action->data().toString()) && !action->icon().isNull())
                action->setIcon(glyph());
    }

    // OBS 32+ lists source types in the Add Source dialog's sourceTypeList.
    static void brand_type_list(QListWidget *list)
    {
        if (!list) return;
        const char *display = obs_source_get_display_name(source_id);
        const QString flux_name = display ? QString::fromUtf8(display) : QString();
        for (int row = 0; row < list->count(); ++row) {
            QListWidgetItem *item = list->item(row);
            bool flux = !flux_name.isEmpty() && item->text() == flux_name;
            for (int role = Qt::UserRole; !flux && role <= Qt::UserRole + 8; ++role)
                flux = is_flux_source_id(item->data(role).toString());
            if (flux)
                item->setIcon(glyph());
        }
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event && event->type() == QEvent::Show) {
            const char *class_name = watched->metaObject()->className();
            if (std::strcmp(class_name, "SourceTreeItem") == 0) {
                const QPointer<QWidget> item = static_cast<QWidget *>(watched);
                // OBS fills the item's labels right after showing it.
                QTimer::singleShot(0, this, [item] { brand_source_tree_item(item); });
            } else if (auto *menu = qobject_cast<QMenu *>(watched)) {
                brand_menu(menu);
            } else if (auto *list = qobject_cast<QListWidget *>(watched);
                       list && list->objectName() == QLatin1String("sourceTypeList")) {
                const QPointer<QListWidget> guarded = list;
                brand_type_list(list);
                QTimer::singleShot(0, this, [guarded] { brand_type_list(guarded); });
            } else if (auto *button = qobject_cast<QPushButton *>(watched);
                       button && (button->toolTip() == QString::fromUtf8(cue_tooltip) ||
                                  button->toolTip() == QString::fromUtf8(uncue_tooltip))) {
                const QPointer<QWidget> parent = button->parentWidget();
                // Wait until OBS has finished adding both rows. The context
                // and QPointer also make property-view rebuilds safe.
                QTimer::singleShot(0, this, [parent] { arrange(parent); });
            }
        }
        return QObject::eventFilter(watched, event);
    }
};
