#pragma once

#include "title-data.h"

#include <QString>

#include <functional>
#include <string>
#include <vector>

/* Built-in template series: Minimal, Broadcast, Podcast, TV Panel, Events,
 * Live Events, Seminars and Virtual Sets, and the collections after television
 * programmes (Evening News, Morning Show, Debate Night, Investigation, Sports
 * Studio, Quiz Show, Talent Show, Cooking Show), Gaming and Retro, each with
 * a Stinger transition.
 *
 * Every template is authored as ordinary Flux Motion layers with In/Out layer
 * transitions and a pause or loop position between them, so the same document
 * cues in OBS and exports to a Motion Graphics Template with protected intro
 * and outro regions. Stingers (ids ending in 90) are Stinger documents that
 * cover the frame at their transition point. Virtual Sets are 3D scenes with
 * several cameras and scene-mask talent positions; their models and textures
 * live in data/virtual-sets. */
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
/* progress, when given, is called with the steps done, the steps in all and a
 * short description before each step, so a caller can show that the first
 * installation is working. It is not called when nothing needs writing. */
using InstallProgress = std::function<void(int done, int total, const QString &what)>;

void install_builtin_templates(
    const QString &root_path,
    const std::function<std::string(const Title &)> &screenshot,
    const InstallProgress &progress = {});

} // namespace fxm::templates
