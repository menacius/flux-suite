#pragma once

#include <QString>

#include <cstdint>

/* Title server for Flux Broadcaster.
 *
 * Flux Broadcaster starts the renderer with --broadcaster-title-server and
 * talks to it over stdin/stdout, one command per line, fields separated by
 * tabs. Each title the broadcaster shows is a live Flux Motion title source
 * here (the same source, cue logic and GPU compositor as the OBS plugin). It
 * renders every frame of this process's libobs video clock into one of three
 * D3D11 textures shared with the broadcaster's D3D12 engine on the same GPU,
 * and signals a shared fence with the frame's value; no pixels cross the
 * CPU.
 *
 * A frame's value is 4 x (its broadcaster tick, in microseconds of the QPC
 * clock) + the index of the texture it is in: values only grow, and the
 * broadcaster knows which frame belongs to which of its ticks.
 *
 * Broadcaster -> server:
 *   list
 *   attach <key> <title id, or a .fxm/.fxmt file to import> <release fence handle>
 *   detach <key>
 *   cue <key> <row, -1 for the last one cued>   (a title with cue rows is cued in
 *     the store, as the Flux Motion dock does: every source of the title follows)
 *   uncue <key>
 *   grid <tick origin, QPC ns> <fps>   (the broadcaster's tick grid changed)
 *   options <key> <base64 JSON of title source settings>   (protocol 4: camera override,
 *     Scene Masks: the same keys as the OBS source's settings; protocol 7: "camera_plays",
 *     see PROP_CAMERA_PLAYS, with times on the grid's clock in seconds)
 *   scene <name> <width> <height> <tex0> <tex1> <tex2> <ready fence>   (protocol 4: a
 *     broadcaster scene, shared D3D12 textures with the newest in texture value % 3, and
 *     value / 3 the broadcaster tick it belongs to, in microseconds on the QPC clock; a
 *     Scene Mask whose scene setting is <name> shows it)
 *   scene-gone <name>
 *   req <n> <command> <args>...   (protocol 2: edits of the store from the Graphics dock)
 *     camera-previews <id> (protocol 4: "json:" + base64 {camera id: base64 PNG}) |
 *     new <name> | import <.fxm/.fxmt file> | duplicate <id> | rename <id> <name> |
 *     delete <id> | export <id> <file> | row-add <id> <after row, a copy of it; -1 at the
 *     end> | row-delete <id> <row> | row-move <id> <row> <-1|1> |
 *     cell <id> <row> <column> <value, escaped> |
 *     rows-set <id> <append 0|1> <base64 of a JSON array of rows, each an array of cells>
 *   quit
 * Server -> broadcaster:
 *   ready <protocol version>
 *   title <id> <name> <width> <height> <duration s>   (one per title, after list)
 *   columns <id> <header>...                        (after its title, when it has cue rows:
 *                                                    the exposed layers' column headers)
 *   kinds <id> <t|i|s>...                           (each column: text, image, or a text
 *                                                    with one value for every row)
 *   row <id> <index> <label> <cell>...              (the cue rows: exposed values joined,
 *                                                    then each value, escaped: \t \n \r \\;
 *                                                    at most 1000)
 *   thumb <id> <PNG in base64>                      (the title's stored screenshot, 192x108
 *                                                    at most; none when it has none)
 *   titles-end
 *   attached <key> <width> <height> <texture 0> <texture 1> <texture 2> <ready fence> <audio>
 *     (audio: a file mapping with the title's sound, broadcaster-title-audio.h;
 *     0 when it could not be created)
 *   failed <key> <message>
 *   status <key> <active> <ending> <pending> <remaining s>
 *   cue-frame <key> <value> <state>
 *   gpu <ms>   (protocol 9: the GPU time of a frame of all the titles, the average of the
 *     last half second; when it changed)
 *   shaders <done> <total>   (protocol 10: shaders compiled for the first time, for the
 *     status bar; total 0 when that is over)
 *   titles-changed   (the store changed, here or in the editor; list again)
 *   done <n> <1|0> <result: a title id or row; or the error>   (answers req <n>)
 *   detached <key> <message>   (dropped, e.g. its size changed; attach again)   (first frame on air 1, in the outro 2, off 0)
 *
 * Handles are this process's NT handle values; the broadcaster duplicates
 * them. The release fence is the broadcaster's: it signals, after each of its
 * frames, the newest value it had seen, and the server reuses a texture only
 * once that reached the value written two frames before, so it never
 * overwrites a texture being read.
 *
 * libobs' video clock, which ticks the title sources and renders them, runs
 * 0.5 ms after each broadcaster tick (--tick-origin-ns, grid), and the
 * broadcaster waits (up to 8 ms) for the frame of its tick: a cue sent before
 * a tick is in that tick's frame. */
/* Without config_root, the store is the Flux Motion editor's. */
int run_broadcaster_title_server(const QString &obs_bin_root, const QString &config_root,
                                 const QString &project_scope, const QString &data_root,
                                 const QString &adapter_luid, double fps, std::int64_t tick_origin_ns);
