#pragma once

/* A recording into an MP4 without encoding again: the streams are copied.
 * The original is left as it is. */

#include <string>

namespace flux::broadcaster::media {

/* source: a media file; target: the MP4 to write (UTF-8 paths). It is
 * written next to target under a temporary name and takes its name only
 * when complete. False with error when it could not be done. */
bool remux_to_mp4(const std::string &source, const std::string &target, std::string &error);

} // namespace flux::broadcaster::media
