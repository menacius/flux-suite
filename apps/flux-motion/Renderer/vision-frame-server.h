#pragma once

#include <QString>

/* Flux Motion's graphics for Flux Vision: exact pictures of title files at any
 * time, with the clip's own texts, camera and pictures in the scene masks.
 *
 * One JSON object a line, on stdin and stdout; every request has an "id" that
 * its answer repeats, with "ok" and, when false, "error". Pictures travel in
 * shared memory (blue first, premultiplied, rows without padding). Flux Vision
 * declares the other end in src/core/motion/motion-server.cpp: change both
 * together and bump kVisionProtocol.
 *
 *   {"event":"ready","protocol":1}               once, when it can draw
 *   describe {path}                              -> info
 *   frame {key,path,settings,time,until,fps,portrait,shm,capacity,
 *          inputs:[{place,shm,width,height,serial}]}
 *                                                -> {width,height}
 *     time: seconds since the clip's beginning; until: when it ends (0: not
 *     known), so that a graphic that loops or holds plays its ending there.
 *   close {key}
 *   audio {path,settings,until,out}              -> {sound: whether it has any}
 *   templates                                    -> {root,entries}
 *   titles                                       -> {titles:[info]}  (of the store)
 *   export {title,out}
 *
 * info: {title,name,width,height,duration,frameRate,mode (0 once, 1 loops, 2
 * holds),hasAudio,portrait,fields:[{id,name,kind,value}],cameras:[{id,name,
 * begin,end}],places:[{id,name}],picture (PNG, base64)}
 *
 * store: the Flux Motion editor's own store, for titles and export; otherwise
 * one of its own that goes with it. */
int run_vision_frame_server(const QString &obs_bin_root, const QString &config_root, const QString &project_scope,
                            const QString &data_root, const QString &adapter_luid, bool store);
