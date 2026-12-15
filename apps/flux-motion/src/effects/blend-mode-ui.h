#pragma once

/* The one compositing-mode menu, grouped by how the modes combine. Include
 * after the header that declares fxm_tr(). */

#include "blend-modes.h"

#include <QAbstractItemView>
#include <QComboBox>
#include <QStandardItemModel>

inline void add_blend_mode_items(QComboBox *combo, bool include_alpha_modes = false)
{
    if (!combo)
        return;
    auto *model = qobject_cast<QStandardItemModel *>(combo->model());
    BlendModeGroup group = BlendModeGroup::Alpha;
    for (const BlendModeInfo &info : kBlendModes) {
        if (!include_alpha_modes && info.group == BlendModeGroup::Alpha)
            continue;
        if (info.group != group) {
            group = info.group;
            if (combo->count() > 0)
                combo->insertSeparator(combo->count());
            combo->addItem(fxm_tr(blend_mode_group_label_key(group)));
            if (model) {
                QStandardItem *header = model->item(combo->count() - 1);
                header->setFlags(Qt::NoItemFlags);
                QFont font = combo->font();
                font.setBold(true);
                header->setFont(font);
            }
        }
        combo->addItem(fxm_tr(info.label_key), static_cast<int>(info.mode));
    }
    combo->setMaxVisibleItems(30);
    combo->view()->setMinimumWidth(190);
    const int normal = combo->findData(static_cast<int>(EffectBlendMode::Normal));
    combo->setCurrentIndex(normal);
}
