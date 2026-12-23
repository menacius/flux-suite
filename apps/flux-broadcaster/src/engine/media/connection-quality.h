#pragma once

/* How good a stream output's connection is, from what its muxer sees. */

#include "muxer.h"

namespace flux::broadcaster::media {

/* 4 excellent, 3 good, 2 fair, 1 poor, 0 no connection, -1 not known yet.
 * congestion: the share of the muxer's queue limit that waits to be sent;
 * sinceDrop, sinceReconnect: seconds since the last dropped frame and the
 * last reconnection. */
inline int connection_quality(MuxerState state, double congestion, double sinceDrop, double sinceReconnect)
{
    if (state == MuxerState::Reconnecting || state == MuxerState::Failed)
        return 0;
    if (state != MuxerState::Active)
        return -1;
    if (sinceDrop < 10.0 || congestion >= 0.5)
        return 1;
    if (sinceReconnect < 30.0 || congestion >= 0.2)
        return 2;
    return congestion >= 0.07 ? 3 : 4;
}

} // namespace flux::broadcaster::media
