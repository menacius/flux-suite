#pragma once

/* The VST3 effects installed: the standard folders (and FLUX_BROADCASTER_VST3)
 * looked through once per run. A file is asked what it holds in a process of
 * its own, so one that crashes or hangs takes nothing with it; the answers
 * are kept in vst3.json until the file changes. */

#include <QList>
#include <QString>

struct Vst3Entry {
    QString path, id, name, vendor;
};

/* Sorted by name. The first call looks through the folders (it may take a
 * while for files not seen before). */
const QList<Vst3Entry> &vst3Catalog();

/* "--vst3-scan <file>": prints what the file holds, for vst3Catalog(). */
int vst3ScanMain(const QString &path);
