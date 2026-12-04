#pragma once

#include <QString>

#include <functional>

class QWidget;

namespace fxm::templates_ui {

/* What the surrounding application does with a chosen template. */
struct LibraryHost {
    /* Label of the primary button, e.g. "Add to my titles". */
    QString use_label;
    /* Brings the template file into the host; true closes the library. */
    std::function<bool(QWidget *window, const QString &path)> use;
    /* Optional metadata editor; true reloads the library. */
    std::function<bool(QWidget *window, const QString &path)> edit;
};

/* Installs any missing built-in templates and shows the library over `parent`.
 * Only one library window exists per parent. */
void show_template_library(QWidget *parent, const QString &root_path,
                           LibraryHost host);

} // namespace fxm::templates_ui
