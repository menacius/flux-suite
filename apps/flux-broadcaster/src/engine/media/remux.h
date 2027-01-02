#pragma once

/* A recording into an MP4 without encoding again: the streams are copied.
 * The original is left as it is. */

#include <functional>
#include <string>

namespace flux::broadcaster::media {

/* source: a media file; target: the MP4 to write (UTF-8 paths). It is
 * written next to target under a temporary name and takes its name only
 * when complete. False with error when it could not be done. progress: told
 * how far it is, 0 to 1; when it returns false the work stops (and nothing of
 * it is left). */
bool remux_to_mp4(const std::string &source, const std::string &target, std::string &error,
                  const std::function<bool(double)> &progress = {});

} // namespace flux::broadcaster::media
