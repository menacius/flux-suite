/* ══════════════════════════════════════════════════════════════════
 *  Actions
 * ══════════════════════════════════════════════════════════════════ */
void TitleDock::on_add()
{
    QDialog dialog(this);
    dialog.setWindowTitle(fxm_tr("OBSTitles.NewTitle"));
    auto *layout = new QVBoxLayout(&dialog);
    auto *form = new QFormLayout;
    auto *name_edit = new QLineEdit(fxm_tr("OBSTitles.NewTitle"), &dialog);
    form->addRow(fxm_tr("OBSTitles.TitleNamePrompt"), name_edit);
    layout->addLayout(form);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    name_edit->selectAll();
    name_edit->setFocus();

    if (dialog.exec() != QDialog::Accepted || name_edit->text().trimmed().isEmpty())
        return;

    auto title = TitleDataStore::instance().create_title(name_edit->text().trimmed().toStdString());
    /* Blank titles are element-defined. With no exposed text or scene-mask
     * elements yet, the neutral starting type is Graphic; Stinger-specific
     * setup remains available from Graphic Properties after creation. */
    title->graphic_type = TitleGraphicType::Graphic;
    title->preview_screenshot_png_base64 = title_screenshot_png_base64(title_screenshot_image(*title)).toStdString();
    TitleDataStore::instance().save();
    TitleDataStore::instance().notify_change();
    select_title(title->id);
    on_edit();
}


void TitleDock::on_add_from_templates_library()
{
    fxm::templates_ui::LibraryHost host;
    host.use_label = fxm_tr("OBSTitles.TemplateAddToTitles");
    host.use = [this](QWidget *window, const QString &path) {
        std::string error;
        TitleImportDiagnostics diagnostics;
        auto imported = TitleDataStore::instance().import_title(
            path.toStdString(), &error, &diagnostics);
        if (!imported) {
            QMessageBox::warning(window, fxm_tr("OBSTitles.ImportTitleTemplate"),
                                 QString::fromStdString(error));
            return false;
        }
        complete_import_diagnostics(*imported, diagnostics);
        select_title(imported->id);
        status_lbl_->setText(fxm_tr("OBSTitles.ImportedStatusFormat")
            .arg(QString::fromStdString(imported->name)));
        if (!diagnostics.empty()) {
            show_import_diagnostics(
                this,
                QStringList{import_diagnostics_text(
                    QString::fromStdString(imported->name), diagnostics)});
        }
        return true;
    };
    host.edit = [](QWidget *window, const QString &path) {
        return prompt_edit_template_file_metadata(window, path);
    };
    fxm::templates_ui::show_template_library(this, template_library_root_path(),
                                             std::move(host));
    refresh();
}

void TitleDock::on_duplicate()
{
    auto src = TitleDataStore::instance().get_title(selected_id());
    if (!src) return;

    /* Deep copy by round-tripping through data store */
    auto dup = TitleDataStore::instance().create_title(src->name + obs_text_std("OBSTitles.CopySuffix"));
    dup->description = src->description;
    dup->creator = src->creator;
    dup->creation_date = src->creation_date;
    dup->duration  = src->duration;
    dup->bg_color  = src->bg_color;
    dup->width     = src->width;
    dup->height    = src->height;

    dup->layers.clear();
    for (auto &l : src->layers) {
        auto nl = std::make_shared<Layer>(*l);
        nl->id = TitleDataStore::make_uuid();
        dup->layers.push_back(nl);
    }
    TitleDataStore::instance().notify_change();
    TitleDataStore::instance().save();
    select_title(dup->id);
}

void TitleDock::on_rename()
{
    auto title = TitleDataStore::instance().get_title(selected_id());
    if (!title) return;

    QImage screenshot = title_screenshot_image(*title);
    const QString screenshot_base64 = title_screenshot_png_base64(screenshot);
    if (!screenshot_base64.isEmpty())
        title->preview_screenshot_png_base64 = screenshot_base64.toStdString();

    TitleTemplateExportMetadata metadata;
    if (!prompt_template_metadata(this, *title, screenshot, metadata, nullptr,
                                  fxm_tr("OBSTitles.EditTemplateMetadata")))
        return;

    TitleDataStore::instance().rename_title(title->id, metadata.title);
    title->description = metadata.description;
    title->creator = metadata.creator;
    title->creation_date = metadata.creation_date;
    TitleDataStore::instance().save();
    TitleDataStore::instance().notify_change();
    select_title(title->id);
}

void TitleDock::on_export()
{
    auto title = TitleDataStore::instance().get_title(selected_id());
    if (!title) return;

    QImage screenshot = title_screenshot_image(*title);
    QString screenshot_base64 = title_screenshot_png_base64(screenshot);
    if (screenshot_base64.isEmpty()) {
        QMessageBox::warning(this, fxm_tr("OBSTitles.ExportTitleTemplate"),
                             fxm_tr("OBSTitles.TemplateScreenshotFailed"));
        return;
    }

    title->preview_screenshot_png_base64 = screenshot_base64.toStdString();
    TitleDataStore::instance().save();

    TitleTemplateExportMetadata metadata;
    metadata.screenshot_png_base64 = title->preview_screenshot_png_base64;
    bool save_in_template_library = false;
    if (!prompt_template_metadata(this, *title, screenshot, metadata, &save_in_template_library))
        return;

    QString safe_name = QString::fromStdString(metadata.title).trimmed();
    if (safe_name.isEmpty()) safe_name = fxm_tr("OBSTitles.TemplateFileDialogTitle");
    safe_name = fxm_safe_file_name(safe_name);

    QString path;
    QString selected_filter;
    if (save_in_template_library) {
        QStringList hierarchy;
        const QString category = sanitized_template_category_path(QString::fromStdString(metadata.category));
        const QString subcategory = sanitized_template_category_path(QString::fromStdString(metadata.subcategory));
        const QString collection = sanitized_template_category_path(QString::fromStdString(metadata.collection));
        if (!category.isEmpty()) hierarchy << category;
        if (!subcategory.isEmpty()) hierarchy << subcategory;
        if (!collection.isEmpty()) hierarchy << collection;
        QString library_path = template_library_root_path();
        if (!hierarchy.isEmpty()) library_path = QDir(library_path).filePath(hierarchy.join('/'));
        QDir().mkpath(library_path);
        path = QDir(library_path).filePath(safe_name + QStringLiteral(".fxmt"));
    } else {
        path = QFileDialog::getSaveFileName(
            this, fxm_tr("OBSTitles.ExportTitleTemplate"),
            QDir(template_library_root_path()).filePath(safe_name + QStringLiteral(".fxmt")),
            fxm_tr("OBSTitles.TemplateFileFilter"), &selected_filter);
        if (path.isEmpty()) return;

        if (QFileInfo(path).suffix().isEmpty()) {
            path += selected_filter.contains(QStringLiteral("*.fxmp"))
                ? QStringLiteral(".fxmp") : QStringLiteral(".fxmt");
        }
    }

    const bool packed = QFileInfo(path).suffix().compare(
        QStringLiteral("fxmp"), Qt::CaseInsensitive) == 0;
    PackedTitleExportOptions packed_options;
    if (packed && !prompt_packed_title_options(this, packed_options))
        return;
    std::string error;
    const bool exported = packed
        ? TitleDataStore::instance().export_packed_title(
              title->id, path.toStdString(), metadata, packed_options, &error)
        : TitleDataStore::instance().export_title(
              title->id, path.toStdString(), metadata, &error);
    if (!exported) {
        QMessageBox::warning(this, fxm_tr("OBSTitles.ExportTitleTemplate"),
                             QString::fromStdString(error));
        return;
    }

    status_lbl_->setText(fxm_tr("OBSTitles.ExportedStatusFormat").arg(QFileInfo(path).fileName()));
}

void TitleDock::on_export_mogrt()
{
    auto title = TitleDataStore::instance().get_title_snapshot(selected_id());
    if (!title) return;
    fxm::mogrt::run_export_dialog(this, *title);
}

/* Outside the editor there is no playhead: start on the middle frame, where
 * entry transitions have usually finished. */
void TitleDock::on_export_image()
{
    auto title = TitleDataStore::instance().get_title_snapshot(selected_id());
    if (!title) return;
    fxm::image_export::run_export_dialog(this, *title, title->duration * 0.5);
}

void TitleDock::on_export_kdenlive()
{
    auto title = TitleDataStore::instance().get_title_snapshot(selected_id());
    if (!title) return;
    fxm::kdenlive::run_export_dialog(this, *title, title->duration * 0.5);
}

static QString project_import_graphic_type_name(TitleGraphicType type)
{
    switch (type) {
    case TitleGraphicType::Graphic:
        return fxm_tr("OBSTitles.GraphicTypeGraphic");
    case TitleGraphicType::Mask:
        return fxm_tr("OBSTitles.GraphicTypeMask");
    case TitleGraphicType::Stinger:
        return fxm_tr("OBSTitles.GraphicTypeStinger");
    case TitleGraphicType::Title:
    default:
        return fxm_tr("OBSTitles.Title");
    }
}

static bool select_project_titles_for_import(
    QWidget *parent, const TitleProject &project,
    std::vector<std::shared_ptr<Title>> *selected_titles)
{
    if (!selected_titles)
        return false;
    selected_titles->clear();

    if (project.titles.size() <= 1) {
        for (const auto &title : project.titles)
            if (title) selected_titles->push_back(title);
        return !selected_titles->empty();
    }

    QDialog dialog(parent);
    dialog.setObjectName(QStringLiteral("fxmProjectImportSelectionDialog"));
    dialog.setWindowTitle(fxm_tr("OBSTitles.ImportProjectSelectionTitle"));
    dialog.setMinimumSize(440, 320);

    auto *layout = new QVBoxLayout(&dialog);
    auto *description = new QLabel(
        fxm_tr("OBSTitles.ImportProjectSelectionDescription")
            .arg(QString::fromStdString(project.name))
            .arg(static_cast<int>(project.titles.size())),
        &dialog);
    description->setWordWrap(true);
    layout->addWidget(description);

    auto *items = new QListWidget(&dialog);
    items->setObjectName(QStringLiteral("fxmProjectImportItems"));
    items->setAlternatingRowColors(true);
    items->setSelectionMode(QAbstractItemView::NoSelection);
    layout->addWidget(items, 1);

    int project_index = 0;
    for (const auto &title : project.titles) {
        if (!title) {
            ++project_index;
            continue;
        }
        const QString title_name = QString::fromStdString(title->name).trimmed();
        auto *item = new QListWidgetItem(
            QStringLiteral("%1  —  %2")
                .arg(title_name.isEmpty() ? fxm_tr("OBSTitles.Untitled") : title_name,
                     project_import_graphic_type_name(title_display_graphic_type(*title))),
            items);
        item->setData(Qt::UserRole, project_index);
        item->setFlags((item->flags() | Qt::ItemIsUserCheckable) &
                       ~Qt::ItemIsSelectable);
        item->setCheckState(Qt::Checked);
        ++project_index;
    }

    auto *selection_actions = new QHBoxLayout();
    auto *select_all = new QPushButton(
        fxm_tr("OBSTitles.SelectAll"), &dialog);
    auto *select_none = new QPushButton(
        fxm_tr("OBSTitles.SelectNone"), &dialog);
    selection_actions->addWidget(select_all);
    selection_actions->addWidget(select_none);
    selection_actions->addStretch();
    layout->addLayout(selection_actions);

    auto *buttons = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    auto *import_button = buttons->button(QDialogButtonBox::Ok);
    import_button->setText(fxm_tr("OBSTitles.ImportSelectedProjectItems"));
    layout->addWidget(buttons);

    const auto update_import_enabled = [items, import_button]() {
        bool any_checked = false;
        for (int row = 0; row < items->count(); ++row) {
            if (items->item(row)->checkState() == Qt::Checked) {
                any_checked = true;
                break;
            }
        }
        import_button->setEnabled(any_checked);
    };
    QObject::connect(items, &QListWidget::itemChanged, &dialog,
                     [update_import_enabled](QListWidgetItem *) {
                         update_import_enabled();
                     });
    QObject::connect(select_all, &QPushButton::clicked, &dialog, [items]() {
        for (int row = 0; row < items->count(); ++row)
            items->item(row)->setCheckState(Qt::Checked);
    });
    QObject::connect(select_none, &QPushButton::clicked, &dialog, [items]() {
        for (int row = 0; row < items->count(); ++row)
            items->item(row)->setCheckState(Qt::Unchecked);
    });
    QObject::connect(buttons, &QDialogButtonBox::accepted,
                     &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected,
                     &dialog, &QDialog::reject);
    update_import_enabled();

    if (dialog.exec() != QDialog::Accepted)
        return false;

    for (int row = 0; row < items->count(); ++row) {
        const auto *item = items->item(row);
        if (item->checkState() != Qt::Checked)
            continue;
        const int index = item->data(Qt::UserRole).toInt();
        if (index >= 0 && index < static_cast<int>(project.titles.size()) &&
            project.titles[static_cast<std::size_t>(index)]) {
            selected_titles->push_back(
                project.titles[static_cast<std::size_t>(index)]);
        }
    }
    return !selected_titles->empty();
}

void TitleDock::import_title_paths(const QStringList &paths)
{
    if (paths.isEmpty())
        return;

    int imported_count = 0;
    QStringList failures;
    QStringList diagnostic_blocks;
    std::shared_ptr<Title> last_imported;
    bool selection_cancelled = false;
    bool project_titles_appended = false;

    for (const QString &path : paths) {
        const QFileInfo info(path);
        if (!info.exists() || !info.isFile() || !info.isReadable())
            continue;
        const QString suffix = info.suffix().toLower();
        if (suffix != QStringLiteral("fxmp") && suffix != QStringLiteral("fxmt") &&
            suffix != QStringLiteral("fxmproj") && suffix != QStringLiteral("json"))
            continue;

        std::string error;
        if (suffix == QStringLiteral("fxmproj")) {
            TitleProject project;
            if (!TitleDataStore::instance().read_project(
                    info.absoluteFilePath().toStdString(), &project, &error)) {
                const QString message = error.empty()
                    ? fxm_tr("OBSTitles.ImportFailed")
                    : QString::fromStdString(error);
                failures.push_back(
                    QStringLiteral("%1 — %2").arg(info.fileName(), message));
                continue;
            }

            std::vector<std::shared_ptr<Title>> selected_titles;
            if (!select_project_titles_for_import(
                    this, project, &selected_titles)) {
                selection_cancelled = true;
                continue;
            }

            TitleProject selection = project;
            selection.titles = selected_titles;
            selection.active_title_id = selected_titles.front()->id;
            const auto added_ids =
                TitleDataStore::instance().append_project(selection);
            if (added_ids.empty()) {
                failures.push_back(
                    QStringLiteral("%1 — %2")
                        .arg(info.fileName(), fxm_tr("OBSTitles.ImportFailed")));
                continue;
            }

            project_titles_appended = true;
            imported_count += static_cast<int>(added_ids.size());
            for (const std::string &added_id : added_ids) {
                auto imported = TitleDataStore::instance().get_title(added_id);
                if (!imported)
                    continue;
                TitleImportDiagnostics diagnostics;
                complete_import_diagnostics(*imported, diagnostics);
                if (!diagnostics.empty()) {
                    diagnostic_blocks.push_back(import_diagnostics_text(
                        QString::fromStdString(imported->name), diagnostics));
                }
                last_imported = imported;
            }
            continue;
        }

        TitleImportDiagnostics diagnostics;
        auto imported = TitleDataStore::instance().import_title(
            info.absoluteFilePath().toStdString(), &error, &diagnostics);
        if (!imported) {
            const QString message = error.empty() ? fxm_tr("OBSTitles.ImportFailed") : QString::fromStdString(error);
            failures.push_back(QStringLiteral("%1 — %2").arg(info.fileName(), message));
            continue;
        }

        complete_import_diagnostics(*imported, diagnostics);
        if (!diagnostics.empty()) {
            diagnostic_blocks.push_back(import_diagnostics_text(
                QString::fromStdString(imported->name), diagnostics));
        }
        last_imported = imported;
        ++imported_count;
    }

    if (project_titles_appended)
        TitleDataStore::instance().save();

    if (imported_count > 0)
        refresh();

    if (last_imported)
        select_title(last_imported->id);

    if (imported_count == 1 && last_imported) {
        status_lbl_->setText(fxm_tr("OBSTitles.ImportedStatusFormat").arg(QString::fromStdString(last_imported->name)));
    } else if (imported_count > 1) {
        status_lbl_->setText(fxm_tr("OBSTitles.ImportedTitleTemplates").arg(imported_count));
    }

    if (!failures.isEmpty()) {
        QMessageBox::warning(this, fxm_tr("OBSTitles.ImportTitleTemplate"),
                             fxm_tr("OBSTitles.SomeTemplatesImportFailed")
                                 .arg(failures.join(QStringLiteral("\n"))));
    } else if (imported_count == 0 && !selection_cancelled) {
        QMessageBox::warning(this, fxm_tr("OBSTitles.ImportTitleTemplate"),
                             fxm_tr("OBSTitles.NoSupportedTemplatesImported"));
    }

    show_import_diagnostics(this, diagnostic_blocks);
}

void TitleDock::on_import()
{
    const QStringList paths = QFileDialog::getOpenFileNames(
        this, fxm_tr("OBSTitles.ImportTitleTemplate"), QString(),
        fxm_tr("OBSTitles.ImportFileFilter"));
    if (paths.isEmpty()) return;

    import_title_paths(paths);
}

void TitleDock::on_delete()
{
    const auto ids = selected_title_ids();
    if (ids.empty()) return;

    int target_row = -1;
    if (list_) {
        int first_selected_row = list_->count();
        for (int i = 0; i < list_->count(); ++i) {
            auto *item = list_->item(i);
            if (item && item->isSelected())
                first_selected_row = std::min(first_selected_row, i);
        }
        if (first_selected_row < list_->count())
            target_row = first_selected_row;
    }

    DeleteTitleConfirmationResult confirmation;
    if (ids.size() == 1) {
        auto title = TitleDataStore::instance().get_title(ids.front());
        if (!title) return;
        confirmation = confirm_delete_single_title(this, *title);
    } else {
        confirmation = confirm_delete_multiple_titles(this, (int)ids.size());
    }

    if (confirmation.button == QMessageBox::Yes) {
        if (confirmation.delete_sources)
            delete_title_sources_for_ids(ids);

        for (const auto &id : ids) {
            CacheManager::instance().removeTitleCache(QString::fromStdString(id), false);
            TitleDataStore::instance().delete_title(id);
        }
        TitleDataStore::instance().save();
        populate_list();
        if (list_ && list_->count() > 0)
            list_->setCurrentRow(std::clamp(target_row, 0, list_->count() - 1));
        else if (list_)
            list_->clearSelection();
    }
}

void TitleDock::on_edit()
{
    std::string id = selected_id();
    if (id.empty()) return;

    auto *host = fxm::editor_host::editor_host();
    std::string error;
    if (!host || !host->open_title_in_editor(id, &error)) {
        QMessageBox::warning(
            this, fxm_tr("OBSTitles.EditorWindowTitle"),
            error.empty()
                ? fxm_tr("OBSTitles.FluxMotionIsUnavailable")
                : QString::fromStdString(error));
        return;
    }

    const QFileInfo title_store_file(
        QString::fromStdString(TitleDataStore::data_path()));
    title_store_last_modified_ = title_store_file.exists()
        ? title_store_file.lastModified() : QDateTime();
    title_store_last_size_ = title_store_file.exists()
        ? title_store_file.size() : -1;
    title_store_poll_ticks_ = 0;
    external_editor_launched_ = true;
}

void TitleDock::on_add_to_scene()
{
    std::string id = selected_id();
    if (id.empty()) return;

    auto t = TitleDataStore::instance().get_title(id);
    if (!t) return;

    auto *host = fxm::editor_host::editor_host();
    if (!host) {
        QMessageBox::warning(this, fxm_tr("OBSTitles.NoScene"),
                             fxm_tr("OBSTitles.NoActiveScene"));
        return;
    }
    std::string error;
    if (host->add_title_to_current_scene(id, t->name, &error)) {
        status_lbl_->setText(fxm_tr("OBSTitles.AddedToScene"));
    } else {
        QMessageBox::warning(this, fxm_tr("OBSTitles.AddTitleSource"),
                             error.empty()
                                 ? fxm_tr("OBSTitles.CreateSourceFailed")
                                 : QString::fromStdString(error));
    }
}
