#pragma once

/* What other programs read and write: subtitles (SubRip, WebVTT), edit lists
 * (CMX 3600) and Final Cut Pro 7 XML, which Premiere, Resolve and others
 * open. */

#include "project.h"

namespace flux::vision {

/* Of a .srt or .vtt; without ids. */
QList<Caption> read_captions(const QString &text, const Rate &rate);
QString write_srt(const Sequence &sequence);
QString write_vtt(const Sequence &sequence);

/* The cuts of one video track. */
QString write_edl(const Project &project, const Sequence &sequence, qint64 track);
/* skipped: clips of kinds the format does not have. */
QByteArray write_xml(const Project &project, const Sequence &sequence, int *skipped = nullptr);

} // namespace flux::vision
