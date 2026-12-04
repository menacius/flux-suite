#pragma once

#include "title-data.h"

#include <QString>

#include <functional>
#include <string>
#include <vector>

/* Built-in template series (Minimal, Broadcast, Podcast).
 *
 * Every template is authored as ordinary Flux Motion layers with In/Out layer
 * transitions and a pause or loop position between them, so the same document
 * cues in OBS and exports to a Motion Graphics Template with protected intro
 * and outro regions. */
namespace fxm::templates {

struct BuiltinTemplate {
    int id;
    const char *series;      /* library collection (folder) */
    const char *category;
    const char *subcategory;
    const char *title;
    const char *description;
    const char *default_name; /* main headline / name text */
    const char *file_name;
};

const std::vector<BuiltinTemplate> &builtin_templates();

/* Replaces the layers, timing and playback settings of an existing title.
 * Returns false for an unknown template id. */
bool build_builtin_template(Title &title, int template_id,
                            const std::string &main_text);

/* Writes the built-in series below root_path and removes the files of the
 * earlier built-in templates. User-authored templates are never touched.
 * screenshot returns the base64 PNG preview stored in each file (optional). */
void install_builtin_templates(
    const QString &root_path,
    const std::function<std::string(const Title &)> &screenshot);

} // namespace fxm::templates
