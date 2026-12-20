#pragma once

/* Each scene collection has its own Flux Motion titles, live text cues,
 * variables and data sources: the title store is Flux Motion's, under a
 * project scope of the collection's own. The scope is kept in the collection
 * ("titleScope"), so renaming a collection keeps its titles. */

#include <QString>

namespace titlestore {

/* The store's folder: FLUX_BROADCASTER_MOTION_CONFIG, else Flux Motion's. */
QString root();
/* The scope every collection shared before each had its own. */
QString legacyScope();
QString newScope();
/* A store file's name without extension, as Flux Motion names a scope's
 * (safe_scene_collection_file_stem in its title-data.cpp). */
QString fileStem(const QString &scope);
/* Copies the titles, variables and data sources of one scope to another;
 * files the target has already are kept. */
void copy(const QString &from, const QString &to);
/* After a collection file was copied (duplicate, import): when another file
 * in its folder has the same scope, gives this one a scope of its own, with a
 * copy of the titles. */
void separate(const QString &collectionFile);

} // namespace titlestore
