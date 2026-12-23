#pragma once

/* What the application does for plugins (PluginAppServices): captures of the
 * program, preview, a scene or a source with its sound, the lists of scenes
 * and sources, and adding a plugin's source to the edited scene. */

namespace flux::broadcaster::ui {

/* Sets the plugin manager's services. Before the plugins load. */
void install_plugin_services();

} // namespace flux::broadcaster::ui
