#pragma once

#include <QString>

/* Title server for Flux Broadcaster.
 *
 * Flux Broadcaster starts the renderer with --broadcaster-title-server and
 * talks to it over stdin/stdout, one command per line, fields separated by
 * tabs. Each title the broadcaster shows is a live Flux Motion title source
 * here (the same source, cue logic and GPU compositor as the OBS plugin). It
 * renders every frame of this process's libobs video clock into one of three
 * D3D11 textures shared with the broadcaster's D3D12 engine on the same GPU,
 * and signals a shared fence with the frame's serial; no pixels cross the
 * CPU.
 *
 * Broadcaster -> server:
 *   list
 *   attach <key> <title id, or a .fxm/.fxmt file to import> <release fence handle>
 *   detach <key>
 *   cue <key> <row, -1 for the current one>
 *   uncue <key>
 *   quit
 * Server -> broadcaster:
 *   ready <protocol version>
 *   title <id> <name> <width> <height> <duration s>   (one per title, after list)
 *   titles-end
 *   attached <key> <width> <height> <texture 0> <texture 1> <texture 2> <ready fence>
 *   failed <key> <message>
 *   status <key> <active> <ending> <pending> <remaining s>
 *   cue-frame <key> <serial> <state>   (first frame on air 1, in the outro 2, off 0)
 *
 * Handles are this process's NT handle values; the broadcaster duplicates
 * them. The release fence is the broadcaster's: it signals, after each of its
 * frames, the newest serial it had seen, and the server writes serial s only
 * once that reached s - 2, so it never overwrites a texture being read. */
/* Without config_root, the store is the Flux Motion editor's. */
int run_broadcaster_title_server(const QString &obs_bin_root, const QString &config_root,
                                 const QString &project_scope, const QString &data_root,
                                 const QString &adapter_luid, double fps);
