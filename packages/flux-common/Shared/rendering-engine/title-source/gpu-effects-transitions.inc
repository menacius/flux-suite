static bool source_requires_destination_compositing(const Title &title, double time)
{
    if (backdrop_influence_disabled())
        return false;
    for (const auto &layer : title.layers) {
        if (!layer)
            continue;
        const bool needs_destination = layer->type == LayerType::Adjustment ||
            layer->blend_mode != EffectBlendMode::Normal ||
            std::any_of(layer->effects.begin(), layer->effects.end(),
                [](const auto &effect) {
                    return effect.affect_layers_behind &&
                        (effect.enabled || effect.enabled_prop.is_animated());
                });
        if (needs_destination && gpu_layer_chain_visible(title, *layer, time) &&
            gpu_layer_chain_opacity(title, *layer, time) > 0.0)
            return true;
    }
    return false;
}

static void source_hide(void *priv)
{
    auto *data = static_cast<TitleSourceData *>(priv);
    if (!data)
        return;
    data->shown_on_display.store(false, std::memory_order_release);
    fxm::asset_runtime::update_presentation(nullptr, data->asset_presentation,
                                            false, false);
    if (data->audio_runtime) data->audio_runtime->stop(true);
    clear_live_cue_runtime_for_source(data, data->title_id);
    data->cue_timer_row = -1;
    data->cue_timer_elapsed_seconds = 0.0;
    FXM_LOG_TRACE("Source", QStringLiteral("Source hidden title=%1")
        .arg(QString::fromStdString(data->title_id)));
    release_active_scene_mask_scenes(data);
    /* Ordinary OBS scene routing is reversible and does not change the title
     * binding. Retain the resident GPU presentation for instant re-entry. */
}

static uint32_t source_get_width(void *priv)
{
    auto *data = static_cast<TitleSourceData *>(priv);
    if (!data) return 1920;
    auto title = source_dimension_title_for_source(data);
    return title ? clamped_source_dimension(title->width) : 1920;
}

static uint32_t source_get_height(void *priv)
{
    auto *data = static_cast<TitleSourceData *>(priv);
    if (!data) return 1080;
    auto title = source_dimension_title_for_source(data);
    return title ? clamped_source_dimension(title->height) : 1080;
}

static double obs_output_sample_duration()
{
    struct obs_video_info video_info = {};
    if (obs_get_video_info(&video_info) && video_info.fps_num > 0 &&
        video_info.fps_den > 0) {
        return static_cast<double>(video_info.fps_den) /
               static_cast<double>(video_info.fps_num);
    }
    return 1.0 / 60.0;
}

#ifdef FXM_HAS_FLUX_RENDER
static void release_idle_flux_view(TitleGpuRenderSession *session);
static void keep_flux_view(TitleGpuRenderSession *session);
#endif

static void source_video_tick(void *priv, float seconds)
{
    auto *data = static_cast<TitleSourceData *>(priv);
    if (!data)
        return;

    SourceCueStatusPublication cue_status{data};
    const uint64_t diagnostic_tick_serial = ++data->diagnostic_tick_serial;
    const double diagnostic_tick_start_playhead = data->playhead;
    if (seconds < 0.0f || seconds > 0.250f) {
        FXM_LOG_WARNING("SourceTiming", QStringLiteral(
            "event=tick-cadence-anomaly source=%1 title=%2 tick=%3 delta=%4 playhead=%5 playing=%6 visible=%7 shown=%8")
            .arg(data->source ? QString::fromUtf8(obs_source_get_name(data->source)) : QStringLiteral("<null>"))
            .arg(QString::fromStdString(data->title_id))
            .arg(diagnostic_tick_serial)
            .arg(seconds, 0, 'f', 6)
            .arg(data->playhead, 0, 'f', 6)
            .arg(data->playing)
            .arg(data->output_visible.load(std::memory_order_acquire))
            .arg(data->shown_on_display.load(std::memory_order_acquire)));
    }
    FXM_LOG_TRACE("SourceTiming", QStringLiteral(
        "event=tick-begin source=%1 title=%2 tick=%3 delta=%4 playhead=%5 playing=%6 dirty=%7 firstPending=%8 cuePhase=%9")
        .arg(data->source ? QString::fromUtf8(obs_source_get_name(data->source)) : QStringLiteral("<null>"))
        .arg(QString::fromStdString(data->title_id))
        .arg(diagnostic_tick_serial)
        .arg(seconds, 0, 'f', 6)
        .arg(diagnostic_tick_start_playhead, 0, 'f', 6)
        .arg(data->playing)
        .arg(data->dirty)
        .arg(data->first_frame_pending)
        .arg(static_cast<int>(data->cue_phase)));

    if (!source_presentation_generation_is_current(data))
        apply_source_presentation_reset(data, "generation-boundary");

    if (g_source_scene_collection_transition.load(
            std::memory_order_acquire))
        return;

    if (data->title_id.empty()) {
        fxm::asset_runtime::update_presentation(nullptr, data->asset_presentation,
                                                false, false);
        sync_source_audio_active(data, nullptr, "empty-title-binding");
        return;
    }

    const auto now_project_check = std::chrono::steady_clock::now();
    if (!data->project_path.empty() &&
        (data->last_project_reload_check.time_since_epoch().count() == 0 ||
         now_project_check - data->last_project_reload_check >=
             std::chrono::seconds(1))) {
        data->last_project_reload_check = now_project_check;
        reload_source_project(data, false);
    }
    auto authored_title = source_external_cue_control(data, source_title_mutable(data));
    auto title = source_program_playback_title(data, authored_title);
    SourceProgramRuntimeCommit program_commit{
        data, authored_title, title, authored_title ? authored_title->cue_revision : 0};
    if (!title) {
        fxm::asset_runtime::update_presentation(nullptr, data->asset_presentation,
                                                false, false);
        sync_source_audio_active(data, nullptr, "title-missing");
        clear_live_cue_runtime_for_source(data, data->title_id);
        data->cue_timer_row = -1;
        data->cue_timer_elapsed_seconds = 0.0;
        /* The title store may finish restoring after OBS creates its sources.
         * Keep retrying, but invalidate the old GPU poster immediately. The
         * previous implementation left final_texture valid here, so a source
         * rebound during project/scene-collection loading could retain artwork
         * from a title that no longer existed. */
        if (!data->title_missing) {
            data->title_missing = true;
            request_source_presentation_reset(data, "title-missing");
            apply_source_presentation_reset(data, "title-missing");
            data->visual_identity_hash.clear();
            ++data->visual_model_revision;
        }
        data->dirty = true;
        data->first_frame_pending = true;
        return;
    }

    /* libobs ticks every source, including sources absent from all displays.
     * Such a source can never clear first_frame_pending in video_render. Do
     * not repeatedly prepare its entire graph while waiting for that render. */
    if (!data->editor_transport_controlled &&
        !data->shown_on_display.load(std::memory_order_acquire) &&
        !data->scene_mask_foreground_active) {
        if (data->audio_runtime && data->audio_transport_running) {
            data->audio_runtime->stop(true);
            data->audio_transport_running = false;
        }
        data->dirty = true;
        data->first_frame_pending = true;
        return;
    }

    title_gpu_render_session_set_render_request(
        data->gpu_render_session, TitleGpuRenderRequest{
            clamped_source_dimension(title->width),
            clamped_source_dimension(title->height),
            obs_output_sample_duration()});

    const uint64_t audio_membership_revision =
        source_model_revision(data);
    if (audio_membership_revision !=
        data->seen_audio_membership_revision) {
        sync_source_audio_active(data, title, "title-revision-changed");
        data->seen_audio_membership_revision = audio_membership_revision;
    }

    /* Provider threads never touch GPU state. The atomic revision avoids
     * polling/locking the queue on unchanged video ticks; pending notifications
     * are consumed only after a real external state transition. */
    const uint64_t pending_external_revision =
        ExternalDataManager::instance().revision();
    if (pending_external_revision != data->seen_external_data_revision) {
        const auto external_updates =
            ExternalDataManager::instance().take_render_updates();
        (void)external_updates;
    }

    if (data->title_missing) {
        data->title_missing = false;
        request_source_presentation_reset(data, "title-restored");
        apply_source_presentation_reset(data, "title-restored");
        data->visual_identity_hash.clear();
        ++data->visual_model_revision;
    }

    /* Finish source initialization only after the incoming collection's title
     * store is available. Preserve a cue that may already have been issued in
     * the loading gap; otherwise establish the authored uncued/end state. */
    if (data->initial_title_state_pending) {
        const bool cue_already_requested = title->current_cue_row >= 0 ||
            title->pending_cue_row >= 0 || title->cue_uncue_requested;
        if (cue_already_requested) {
            data->force_cue_state_sync = true;
        } else {
            apply_source_cue_end_state(
                data, title, "deferred-source-cue-end-state");
        }
        data->initial_title_state_pending = false;
    }

    /* Activation can race the same store load. Retrying here fixes automatic
     * first-row cueing for sources restored directly into Program. */
    if (data->activation_cue_pending) {
        if (data->scene_mask_foreground_active)
            cue_first_live_text_row_on_activation(data, title);
        data->activation_cue_pending = false;
    }

    /* The editor owns its transport clock. Its private monitored source must
     * never run the program cue state machine or advance a second playhead;
     * it only decodes/mixes audio at the exact editor time and direction. */
    if (data->editor_transport_controlled) {
        sync_editor_transport_override(data);
        const uint64_t revision = source_model_revision(data);
        if (data->audio_runtime) {
            data->audio_runtime->bind_title(title, revision);
            data->audio_runtime->transport(
                data->playhead, data->playing,
                obs_source_active(data->source), false,
                data->editor_playback_reverse,
                data->editor_audio_speed.load(std::memory_order_acquire));
            data->audio_runtime->pump();
        }
        return;
    }

    // Source duplication belongs to OBS: shared Preview/Program sources keep
    // one GPU session. Only a source outside Program displays a poster.
    data->scene_mask_poster = !data->editor_transport_controlled &&
        !data->scene_mask_foreground_active && !data->scene_masks.empty();
    if (data->scene_mask_poster) {
        const bool has_pause = title->playback_mode == 2;
        const double poster_time = has_pause
            ? std::clamp(title->pause_time, 0.0, title->duration)
            : (title->cue_end_behavior == 2 ? 0.0 : title->duration);
        const bool visible = has_pause || title->cue_end_behavior != 1;
        if (data->playhead != poster_time) data->dirty = true;
        data->playhead = poster_time;
        data->playing = false;
        set_source_output_visible(data, visible, "scene-mask-preview-poster");
    }

    if (!data->scene_mask_poster &&
        (data->force_cue_state_sync || title->cue_revision != data->seen_cue_revision)) {
        data->playback_state.store(TitlePlaybackState::Queued,
                                   std::memory_order_release);
        const int requested_cue_row = title->pending_cue_row >= 0
            ? title->pending_cue_row
            : title->current_cue_row;
        const bool is_uncue_request = title->cue_uncue_requested &&
            title->pending_cue_row < 0 && title->current_cue_row >= 0;
        bool cache_gate_ready = true;
        if (!is_uncue_request && requested_cue_row >= 0 &&
            requested_cue_row < static_cast<int>(title->live_text_rows.size()) &&
            !data->portrait &&
            CacheManager::instance().cacheEnabled() &&
            CacheManager::instance().titleCacheability(title) != TitleCacheability::NonCacheable) {
            const auto now = std::chrono::steady_clock::now();
            const bool target_changed = data->cue_cache_check_title_id != title->id ||
                data->cue_cache_check_revision != title->cue_revision ||
                data->cue_cache_check_row != requested_cue_row;
            const bool retry_due = data->last_cue_cache_check.time_since_epoch().count() == 0 ||
                now - data->last_cue_cache_check >= std::chrono::milliseconds(100);
            if (target_changed || retry_due) {
                data->cue_cache_check_ready =
                    CacheManager::instance().prepareLiveCueForPlayback(title, requested_cue_row);
                data->cue_cache_check_title_id = title->id;
                data->cue_cache_check_revision = title->cue_revision;
                data->cue_cache_check_row = requested_cue_row;
                data->last_cue_cache_check = now;
            }
            cache_gate_ready = data->cue_cache_check_ready;
        }

        if (!cache_gate_ready) {
            /* Keep the current cue/frame running, but do not consume the new cue
             * revision. The request is retried after the required prefix/transition
             * is resident in either RAM or SSD. */
            data->waiting_for_cue = true;
            data->dirty = true;
        } else {
            data->force_cue_state_sync = false;
            double loop_end = std::clamp(title->loop_end, title->loop_start, title->duration);
            double pause_time = std::clamp(title->pause_time, 0.0, title->duration);
            const int cue_row_count = live_text_playlist_row_count(*title);
            bool has_pending = title->pending_cue_row >= 0 &&
                               title->pending_cue_row < cue_row_count;
            bool has_current = title->current_cue_row >= 0 &&
                               title->current_cue_row < cue_row_count;
            bool is_uncue = title->cue_uncue_requested && !has_pending && has_current;
            const bool finalize_uncue_without_restart = !has_pending && !has_current &&
                (data->manual_uncue || data->active_cue_row >= 0 ||
                 data->cue_phase == TitleSourceData::CuePhase::OutroOnly);
            if (finalize_uncue_without_restart) {
                /* A second click on a yellow cue finalizes the pending uncue.
                 * Consume the revision as a terminal state instead of falling
                 * through to the ordinary cue-start branch, which would reset
                 * playhead to 0 and replay the title. */
                data->force_cue_state_sync = false;
                data->seen_cue_revision = title->cue_revision;
                data->playing = false;
                data->playback_state.store(TitlePlaybackState::Stopped,
                                           std::memory_order_release);
                data->cue_phase = TitleSourceData::CuePhase::FreeRun;
                data->active_cue_row = -1;
                data->waiting_for_cue = true;
                data->manual_uncue = false;
                data->manual_uncue_floor = -1.0;
                release_active_scene_mask_scenes(data);
                if (title->cue_end_behavior == 1) {
                    set_source_output_visible(data, false,
                                              "cue-finalized-show-nothing");
                } else {
                    set_source_output_visible(data, true,
                                              "cue-finalized-hold-frame");
                    if (title->cue_end_behavior == 2)
                        data->playhead = 0.0;
                }
                data->dirty = true;
            } else {
            data->cue_outro_end = -1.0;
            data->cue_intro_end = -1.0;
            data->manual_uncue = is_uncue;
            if (is_uncue)
                data->manual_uncue_floor = std::clamp(data->playhead, 0.0, title->duration);
            else
                data->manual_uncue_floor = -1.0;
            ExternalDataLog::write_lazy(
                ExternalDataLogLevel::Debug, "CuePlayback", [&]() {
                    std::ostringstream stream;
                    stream << "consume revision title="
                           << ExternalDataLog::sanitize(title->id, 160)
                           << " revision=" << title->cue_revision
                           << " playbackMode=" << title->playback_mode
                           << " current=" << title->current_cue_row
                           << " pending=" << title->pending_cue_row
                           << " active=" << data->active_cue_row
                           << " hasCurrent=" << (has_current ? 1 : 0)
                           << " hasPending=" << (has_pending ? 1 : 0)
                           << " uncue=" << (is_uncue ? 1 : 0)
                           << " playhead=" << data->playhead;
                    return stream.str();
                });
            if (title->playback_mode == 1) {
                if (has_pending) {
                    data->playhead = loop_end;
                    data->cue_phase = TitleSourceData::CuePhase::OutroThenIntro;
                } else if (is_uncue) {
                    /* Manual uncue releases the title from its current frame.
                     * Do not seek to the configured loop boundary: the outro
                     * must continue naturally from the exact on-air position. */
                    data->cue_phase = TitleSourceData::CuePhase::OutroOnly;
                } else {
                    data->playhead = 0.0;
                    data->cue_phase = TitleSourceData::CuePhase::IntroLoop;
                }
            } else if (title->playback_mode == 2 && (has_pending || is_uncue)) {
                /* Cue-to-cue transitions still start from the authored pause
                 * point. Manual uncue, however, resumes from the current
                 * playhead (normally the held pause frame, or an earlier frame
                 * when toggled during the intro). */
                if (has_pending)
                    data->playhead = pause_time;
                data->cue_phase = has_pending
                    ? TitleSourceData::CuePhase::OutroThenIntro
                    : TitleSourceData::CuePhase::OutroOnly;
            } else if (is_uncue) {
                /* Manual uncue is a terminal transition for every playback
                 * mode. Never return to FreeRun here: that would set
                 * playing=true below and restart/continue the title as normal
                 * playback. OutroOnly preserves the current playhead and
                 * funnels all modes through the single end-behavior
                 * finalization path. */
                data->cue_phase = TitleSourceData::CuePhase::OutroOnly;
            } else {
                if (has_pending) {
                    const int committed_row = title->pending_cue_row;
                    apply_live_text_row(title, committed_row);
                    title->current_cue_row = committed_row;
                    title->pending_cue_row = -1;
                    has_current = true;
                    ExternalDataLog::write_lazy(
                        ExternalDataLogLevel::Info, "CuePlayback", [&]() {
                            std::ostringstream stream;
                            stream << "committed pending row immediately title="
                                   << ExternalDataLog::sanitize(title->id, 160)
                                   << " row=" << committed_row
                                   << " rowId=" << ExternalDataLog::sanitize(
                                          live_text_row_id(*title, committed_row), 240)
                                   << " playbackMode=" << title->playback_mode;
                            return stream.str();
                        });
                    source_touch_runtime(data);
                }
                if (!is_uncue)
                    data->playhead = 0.0;
                data->cue_phase = TitleSourceData::CuePhase::FreeRun;
            }
            ExternalDataLog::write_lazy(
                ExternalDataLogLevel::Info, "CuePlayback", [&]() {
                    std::ostringstream stream;
                    stream << "revision action title="
                           << ExternalDataLog::sanitize(title->id, 160)
                           << " playbackMode=" << title->playback_mode
                           << " phase=" << static_cast<int>(data->cue_phase)
                           << " current=" << title->current_cue_row
                           << " pending=" << title->pending_cue_row
                           << " playhead=" << data->playhead;
                    return stream.str();
                });
            /* Persistence handover: skip the time in which nothing that
             * changes is moving. */
            if (data->cue_phase == TitleSourceData::CuePhase::OutroThenIntro &&
                title->cue_persistence_transition) {
                const auto motion = gpu_cue_persistence_motion(
                    *title, cue_persistence_hold_time(*title), title->duration);
                data->playhead = motion.start();
                data->cue_outro_end = motion.end();
            }
            if (has_current)
                data->active_cue_row = title->current_cue_row;
            data->seen_cue_revision = title->cue_revision;
            data->playback_reverse = false;
            data->waiting_for_cue = false;
            data->playing = true;
            data->playback_state.store(TitlePlaybackState::Playing,
                                       std::memory_order_release);
            if (!data->manual_uncue)
                set_source_output_visible(data, true, "cue-started");
            data->dirty = true;
            }
        }
    }

    const uint64_t analysis_revision = source_model_revision(data);
    if (data->analyzed_visual_revision != analysis_revision || data->program_render_dirty) {
        data->has_clock_layer = title_has_clock_layer(title);
        data->has_ticker_layer = title_has_ticker_layer(title);
        data->has_independent_asset_layer = title_has_independent_asset_layer(title);
        data->has_timeline_animation = title_has_animation(title);
        data->has_time_variant_picture = data->has_timeline_animation ||
            CacheManager::instance().titleHasTimelineChanges(*title) ||
            std::any_of(title->layers.begin(), title->layers.end(),
                [](const std::shared_ptr<Layer> &layer) {
                    return layer && text_animator_stack_is_time_dependent(
                                        layer->text_animators);
                });
        data->analyzed_visual_revision = analysis_revision;
    }
    const bool has_clock_layer = data->has_clock_layer;
    const bool has_ticker_layer = data->has_ticker_layer;
    const bool has_independent_asset_layer = data->has_independent_asset_layer;
    const bool has_timeline_animation = data->has_timeline_animation;
    const bool static_clock_title = has_clock_layer && !has_timeline_animation;

    if (data->playing && (!static_clock_title ||
                          data->cue_phase != TitleSourceData::CuePhase::FreeRun)) {
        double dt = (double)seconds;
        const int cue_row_before = title->current_cue_row;
        const bool persistence_before = title->cue_persistence_transition;
        double duration = std::max(0.001, title->duration);
        if (data->manual_uncue && data->manual_uncue_floor >= 0.0 &&
            data->playhead < data->manual_uncue_floor) {
            data->playhead = data->manual_uncue_floor;
        }
        double loop_start = std::clamp(title->loop_start, 0.0, title->duration);
        double loop_end = std::clamp(title->loop_end, loop_start, title->duration);

        const bool ping_pong_loop = title->playback_mode == 1 && title->loop_type == 1 &&
                                    (data->cue_phase == TitleSourceData::CuePhase::FreeRun ||
                                     data->cue_phase == TitleSourceData::CuePhase::IntroLoop);
        if (ping_pong_loop) {
            data->playhead += data->playback_reverse ? -dt : dt;
        } else {
            data->playhead += dt;
        }

        /* The incoming cue has stopped moving: go to the hold point, which
         * shows the same picture. */
        if (data->cue_intro_end >= 0.0 && title->cue_persistence_transition &&
            data->playhead >= data->cue_intro_end) {
            data->playhead = std::max(data->playhead,
                                      cue_persistence_hold_time(*title));
            data->cue_intro_end = -1.0;
        }

        const double outro_end =
            data->cue_phase == TitleSourceData::CuePhase::OutroThenIntro &&
                    data->cue_outro_end >= 0.0
                ? data->cue_outro_end
                : title->duration;

        if (data->cue_phase == TitleSourceData::CuePhase::IntroLoop && loop_end > loop_start) {
            double loop_len = std::max(0.001, loop_end - loop_start);
            if (title->loop_type == 1) {
                if (!data->playback_reverse && data->playhead >= loop_end) {
                    clear_cue_persistence_transition(title);
                    data->playhead = loop_end - std::fmod(data->playhead - loop_end, loop_len);
                    data->playback_reverse = true;
                } else if (data->playback_reverse && data->playhead <= loop_start) {
                    data->playhead = loop_start + std::fmod(loop_start - data->playhead, loop_len);
                    data->playback_reverse = false;
                }
            } else if (data->playhead >= loop_end) {
                clear_cue_persistence_transition(title);
                data->playhead = loop_start + std::fmod(data->playhead - loop_start, loop_len);
            }
        } else if ((data->cue_phase == TitleSourceData::CuePhase::OutroThenIntro ||
                    data->cue_phase == TitleSourceData::CuePhase::OutroOnly) &&
                   data->playhead >= outro_end) {
            double next_intro_time = std::max(0.0, data->playhead - outro_end);
            if (data->cue_phase == TitleSourceData::CuePhase::OutroOnly) {
                data->playhead = title->duration;
                data->playing = false;
                data->playback_state.store(TitlePlaybackState::Stopped,
                                           std::memory_order_release);
                data->cue_phase = TitleSourceData::CuePhase::FreeRun;
                /* The row remains cued until this exact point.  Once the
                 * outro has completed, clear the runtime cue status and apply
                 * the title's configured end behavior instead of forcing every
                 * manual uncue to hide the source. */
                title->current_cue_row = -1;
                title->pending_cue_row = -1;
                title->cue_uncue_requested = false;
                title->cue_persistence_transition = false;
                title->cue_persistent_text_columns.clear();
                data->active_cue_row = -1;
                data->waiting_for_cue = true;
                release_active_scene_mask_scenes(data);
                if (title->cue_end_behavior == 1) {
                    set_source_output_visible(data, false,
                                              "cue-ended-show-nothing");
                } else {
                    set_source_output_visible(data, true,
                                              "cue-ended-hold-frame");
                    if (title->cue_end_behavior == 2)
                        data->playhead = 0.0;
                }
                data->manual_uncue = false;
                data->manual_uncue_floor = -1.0;
                source_touch_runtime(data);
            } else {
                if (title->pending_cue_row >= 0 && title->pending_cue_row < (int)title->live_text_rows.size()) {
                    const int committed_row = title->pending_cue_row;
                    apply_live_text_row(title, committed_row);
                    title->current_cue_row = committed_row;
                    title->pending_cue_row = -1;
                    data->active_cue_row = title->current_cue_row;
                    ExternalDataLog::write_lazy(
                        ExternalDataLogLevel::Info, "CuePlayback", [&]() {
                            std::ostringstream stream;
                            stream << "committed pending row after outro title="
                                   << ExternalDataLog::sanitize(title->id, 160)
                                   << " row=" << committed_row
                                   << " rowId=" << ExternalDataLog::sanitize(
                                          live_text_row_id(*title, committed_row), 240)
                                   << " playbackMode=" << title->playback_mode;
                            return stream.str();
                        });
                    source_touch_runtime(data);
                }
                if (title->playback_mode == 1) {
                    if (loop_end > loop_start && next_intro_time >= loop_end) {
                        next_intro_time = loop_start + std::fmod(next_intro_time - loop_start,
                                                                 std::max(0.001, loop_end - loop_start));
                    }
                    data->playhead = std::clamp(next_intro_time, 0.0, title->duration);
                    data->cue_phase = TitleSourceData::CuePhase::IntroLoop;
                } else {
                    data->playhead = 0.0;
                    data->cue_phase = TitleSourceData::CuePhase::FreeRun;
                }
                data->cue_outro_end = -1.0;
                if (title->cue_persistence_transition) {
                    const auto motion = gpu_cue_persistence_motion(
                        *title, 0.0, cue_persistence_hold_time(*title));
                    data->playhead = motion.start();
                    data->cue_intro_end = motion.end();
                }
            }
            data->playback_reverse = false;
        } else if (data->cue_phase == TitleSourceData::CuePhase::FreeRun) {
            if (title->playback_mode == 1) {
                double loop_len = std::max(0.001, loop_end - loop_start);
                if (loop_end <= loop_start + 0.0001) {
                    if (data->playhead >= title->duration)
                        data->playhead = std::fmod(data->playhead, duration);
                } else if (title->loop_type == 1) {
                    if (!data->playback_reverse && data->playhead >= loop_end) {
                        data->playhead = loop_end - std::fmod(data->playhead - loop_end, loop_len);
                        data->playback_reverse = true;
                    } else if (data->playback_reverse && data->playhead <= loop_start) {
                        data->playhead = loop_start + std::fmod(loop_start - data->playhead, loop_len);
                        data->playback_reverse = false;
                    }
                } else if (data->playhead >= loop_end) {
                    data->playhead = loop_start + std::fmod(data->playhead - loop_end, loop_len);
                }
            } else if (title->playback_mode == 2) {
                double pause_time = std::clamp(title->pause_time, 0.0, title->duration);
                if (data->playhead >= pause_time) {
                    data->playhead = pause_time;
                    data->playing = false;
                    data->playback_state.store(TitlePlaybackState::Paused,
                                               std::memory_order_release);
                    clear_cue_persistence_transition(title);
                }
            } else if (data->playhead >= title->duration) {
                data->playhead = title->duration;
                data->playing  = false;
                data->playback_state.store(TitlePlaybackState::Stopped,
                                           std::memory_order_release);
                if (title->current_cue_row >= 0 || title->pending_cue_row >= 0 || data->active_cue_row >= 0) {
                    /* Automatic completion is an uncue just like a manual
                     * toggle-off.  Always clear the runtime cue identity, then
                     * keep/hide the source according to When cue ends. */
                    title->current_cue_row = -1;
                    title->pending_cue_row = -1;
                    title->cue_persistence_transition = false;
                    title->cue_persistent_text_columns.clear();
                    data->active_cue_row = -1;
                    data->waiting_for_cue = true;
                    release_active_scene_mask_scenes(data);
                    if (title->cue_end_behavior == 1) {
                        set_source_output_visible(data, false,
                                                  "play-once-show-nothing");
                    } else if (title->cue_end_behavior == 2) {
                        data->playhead = 0.0;
                        set_source_output_visible(data, true,
                                                  "play-once-show-first-frame");
                    } else {
                        set_source_output_visible(data, true,
                                                  "play-once-hold-last-frame");
                    }
                    title->cue_uncue_requested = false;
                    data->manual_uncue = false;
                    data->manual_uncue_floor = -1.0;
                    source_touch_runtime(data);
                }
            }
        }
        /* Advancing the clock of a static graphic changes nothing on screen;
         * redraw only for animation, a cue change or the transport stopping. */
        if (data->has_time_variant_picture || !data->playing ||
            title->current_cue_row != cue_row_before ||
            title->cue_persistence_transition != persistence_before)
            data->dirty = true;
    }

    /* Publish the exact source playhead plus a wall-clock cue elapsed timer.
     * This remains active while Pause/Loop titles hold their timeline and is
     * cleared as soon as the source is inactive or the cue actually ends. */
    publish_live_cue_runtime(data, title);

    if (data->output_visible.load(std::memory_order_acquire) &&
        (has_ticker_layer || has_independent_asset_layer))
        data->dirty = true;

    if (static_clock_title || (!data->playing && has_clock_layer)) {
        auto now = std::chrono::steady_clock::now();
        if (now - data->last_clock_refresh >= std::chrono::seconds(1)) {
            data->last_clock_refresh = now;
            data->dirty = true;
        }
    }

    const uint64_t revision = source_model_revision(data);
    if (data->audio_runtime && data->source_audio_active &&
        (data->editor_audio_preview || data->shown_on_display.load(std::memory_order_acquire)) &&
        (data->playing || data->output_visible.load(std::memory_order_acquire) ||
         data->editor_audio_preview)) {
        data->audio_transport_running = true;
        data->audio_runtime->bind_title(title, revision);
        const bool audible = data->editor_audio_preview
            ? obs_source_active(data->source)
            : (data->output_visible.load(std::memory_order_acquire) &&
               data->shown_on_display.load(std::memory_order_acquire) &&
               obs_source_active(data->source));
        data->audio_runtime->transport(data->playhead, data->playing, audible,
                                       false, data->playback_reverse);
        data->audio_runtime->pump();
    } else if (data->audio_runtime && data->audio_transport_running) {
        data->audio_runtime->stop(true);
        data->audio_transport_running = false;
    }
    const uint64_t external_revision = pending_external_revision;
    const bool store_revision_changed =
        revision != data->seen_store_revision;
    const bool external_revision_changed =
        external_revision != data->seen_external_data_revision;
    if (external_revision_changed && title != authored_title &&
        title->external_data_enabled && title->current_cue_row >= 0) {
        apply_live_text_row(title, title->current_cue_row);
        data->program_render_dirty = true;
        data->dirty = true;
    }
    if (store_revision_changed || external_revision_changed) {
        data->seen_store_revision = revision;
        data->seen_external_data_revision = external_revision;
        const QString next_visual_identity =
            CacheManager::instance().contentHashForTitle(*title);
        const bool had_visual_identity =
            !data->visual_identity_hash.isEmpty();
        const bool visual_identity_changed =
            had_visual_identity &&
            data->visual_identity_hash != next_visual_identity;
        const bool external_visual_change =
            external_revision_changed &&
            (!had_visual_identity || visual_identity_changed);
        if (visual_identity_changed) {
            ++data->visual_model_revision;
            request_source_presentation_reset(data,
                                              "title-visual-identity-changed");
            apply_source_presentation_reset(data,
                                            "title-visual-identity-changed",
                                            true);
        }
        data->visual_identity_hash = next_visual_identity;
        data->cached_content_hash = next_visual_identity;
        data->cache_hash_revision = revision;

        /* Authored/store changes retain the existing full reconciliation path.
         * External-only changes refresh GPU/cache state solely when the resolved
         * visual value changed; unrelated fields and equivalent fallbacks do no
         * rendering or cache invalidation. */
        if (store_revision_changed && data->source) {
            obs_data_t *settings = obs_source_get_settings(data->source);
            if (settings) {
                const bool keep_scene_masks_foreground =
                    data->scene_mask_foreground_active;
                refresh_scene_mask_configs(data, settings, title);
                if (keep_scene_masks_foreground)
                    sync_scene_mask_scenes_for_cue(data, title);
                obs_data_release(settings);
            }
        }
        if (!had_visual_identity || visual_identity_changed || external_visual_change) {
            data->effect_layer_cache.clear();
            data->dirty = true;
        }
    }

    /* Operator camera selection. Validated against the current title so a
     * camera removed in the editor falls back to the authored camera. */
    {
        const std::string effective_camera =
            title_source_effective_camera_override(
                *title, data->camera_override_setting);
        if (effective_camera != data->applied_camera_override) {
            data->applied_camera_override = effective_camera;
            title_gpu_render_session_set_camera_override(
                data->gpu_render_session, effective_camera);
            ++data->visual_model_revision;
            data->effect_layer_cache.clear();
            data->dirty = true;
        }
    }

    /* Cameras the host plays: where each is now. The rest of the tick, and the
     * draw, see them there. */
    {
        std::vector<fxm::transform3d::CameraPlayback> now =
            source_camera_playback(data->camera_plays, double(obs_get_video_frame_time()) / 1e9);
        if (now != data->camera_playback) {
            data->camera_playback = std::move(now);
            title_gpu_render_session_camera_moved(data->gpu_render_session);
            data->dirty = true;
        }
    }
    const fxm::transform3d::ScopedCameraPlayback camera_scope(data->camera_playback);
#ifdef FXM_HAS_FLUX_RENDER
    release_idle_flux_view(data->gpu_render_session);
#endif

    sync_scene_mask_scenes_for_cue(data, title);

    /* Looping assets start when the graphic actually appears: the source is
     * displayed and its output is not blanked by the cue state. */
    const bool presented = data->output_visible.load(std::memory_order_acquire);
    fxm::asset_runtime::update_presentation(
        title.get(), data->asset_presentation,
        presented && data->shown_on_display.load(std::memory_order_acquire),
        presented && obs_source_active(data->source));

    if (!data->output_visible.load(std::memory_order_acquire)) {
        data->dirty = false;
        return;
    }

    /* A static source may have rendered a live fallback and become clean while
     * the cache worker was still producing the same frame. Wake it when that
     * exact frame arrives so prerendered output is adopted without waiting for
     * an unrelated model or cue change. */
    const int current_cache_frame =
        CacheManager::instance().frameIndexForTitleTime(*title,
                                                        data->playhead);
    if (take_source_cache_wake_frame(data->cache_wake_state, data->title_id,
                                     current_cache_frame)) {
        data->dirty = true;
        if (TitlePreferences::cache_playback_logging_enabled()) {
            FXM_LOG_INFO(
                "CachePlayback",
                QStringLiteral("consumer=source action=frame-ready-wakeup title=%1 time=%2 frame=%3")
                    .arg(QString::fromStdString(data->title_id))
                    .arg(data->playhead, 0, 'f', 6)
                    .arg(current_cache_frame));
        }
    }

    /* Static titles keep their last GPU graph result. Avoid cache lookups,
     * title snapshots and layer-key walks on every OBS video tick when neither
     * the timeline, clock/ticker content nor the model changed. Scene masks are
     * rendered independently in video_render and therefore remain live. */
    /* Switching the cache changes what a title composites against, so even a
     * static one has to rebuild its graph. */
    if (data->seen_backdrop_isolated != backdrop_influence_disabled()) {
        data->seen_backdrop_isolated = backdrop_influence_disabled();
        data->dirty = true;
    }
    if (!data->dirty && !data->first_frame_pending)
        return;
    /* Nobody draws it: its picture waits until somebody does. */
    if (!data->host_draws.load(std::memory_order_acquire)) {
        data->dirty = true;
        return;
    }

    /* Live rendering stays inside one GPU session. A completed prerender frame
     * may be submitted as the session's final texture; cache misses fall back
     * only to the real-time GPU graph, never to the retired CPU compositor. */
    data->tex_w = clamped_source_dimension(title->width);
    data->tex_h = clamped_source_dimension(title->height);
    if (data->gpu_render_session) {
        bool submitted_cached_frame = false;
        CacheManager &cache = CacheManager::instance();
        const CachePlaybackSettings playback = cache.playbackSettings();
        const TitleCacheability cacheability = cache.titleCacheability(title);
        const bool destination_composite =
            title_requires_destination_compositing(*title);
        /* A flattened cache frame has already lost the destination-dependent
         * layer operations. Screen/Multiply/Overlay/Color and adjustment
         * layers must be evaluated against the actual canvas/scene backdrop. */
        /* Prerendered frames are keyed by the authored title and therefore
         * show the authored camera; a selected camera renders live. */
        if (!destination_composite && !data->portrait && cache.cacheEnabled() &&
            data->applied_camera_override.empty() &&
            data->camera_playback.empty() &&
            cacheability != TitleCacheability::NonCacheable) {
            if (data->cached_content_hash.isEmpty() ||
                data->cache_hash_revision != revision) {
                data->cached_content_hash = cache.contentHashForTitle(*title);
                data->cache_hash_revision = revision;
            }

            int cached_cue_row = title->current_cue_row;
            if (cached_cue_row < 0 && data->manual_uncue &&
                data->cue_phase == TitleSourceData::CuePhase::OutroOnly)
                cached_cue_row = data->active_cue_row;

            /* Live-cue prerenders use a cue-applied title snapshot and
             * therefore a different content-addressed GPU key from the base
             * title. Asking for the base key here could successfully return a
             * resident frame with the wrong text/persistence state, so choose
             * the same cue-aware key family as the QImage fallback. */
            const QString gpu_cache_token = cached_cue_row >= 0 &&
                    cached_cue_row < static_cast<int>(title->live_text_rows.size())
                ? cache.requestLiveCueFrameGpuToken(
                      title, cached_cue_row, data->playhead, false)
                : cache.requestFrameGpuToken(
                      title, data->playhead, false, data->cached_content_hash);
            QImage cached;
            if (gpu_cache_token.isEmpty()) {
                if (cached_cue_row >= 0 &&
                    cached_cue_row < static_cast<int>(title->live_text_rows.size())) {
                    cached = cache.requestLiveCueFrameRealtime(
                        title, cached_cue_row, data->playhead,
                        data->cached_content_hash);
                } else {
                    cached = cache.requestFrameRealtime(
                        title, data->playhead, data->cached_content_hash);
                }
            }

            if (TitlePreferences::cache_playback_logging_enabled()) {
                FXM_LOG_INFO("CachePlayback", QStringLiteral("consumer=source title=%1 time=%2 cueRow=%3 payload=%4 cacheKey=%5 size=%6x%7 cachedOnly=%8")
                    .arg(QString::fromStdString(title->id)).arg(data->playhead, 0, 'f', 6)
                    .arg(cached_cue_row).arg(cached.isNull() ? QStringLiteral("null") : QStringLiteral("ready"))
                    .arg(cached.isNull() ? 0 : cached.cacheKey()).arg(cached.width()).arg(cached.height())
                    .arg(playback.cached_frames_only));
            }

            if (!gpu_cache_token.isEmpty()) {
                if (cacheability == TitleCacheability::PartiallyCacheable) {
                    const TitleDynamicLayerAnalysis analysis =
                        analyze_title_dynamic_layers(*title);
                    if (analysis.has_cacheable_prefix) {
                        submitted_cached_frame =
                            title_gpu_render_session_submit_gpu_cached_prefix(
                                data->gpu_render_session, *title,
                                gpu_cache_token.toStdString(), data->playhead,
                                analysis.first_dynamic_layer,
                                data->visual_model_revision);
                    }
                } else {
                    submitted_cached_frame =
                        title_gpu_render_session_submit_gpu_cached_frame(
                            data->gpu_render_session, *title,
                            gpu_cache_token.toStdString(),
                            data->visual_model_revision);
                }
                if (TitlePreferences::cache_playback_logging_enabled()) {
                    FXM_LOG_INFO("CachePlayback", QStringLiteral(
                        "consumer=source action=%1 title=%2 time=%3 gpuToken=%4")
                        .arg(submitted_cached_frame
                                 ? QStringLiteral("submit-gpu-ram")
                                 : QStringLiteral("reject-gpu-ram"))
                        .arg(QString::fromStdString(title->id))
                        .arg(data->playhead, 0, 'f', 6)
                        .arg(gpu_cache_token));
                }
            } else if (!cached.isNull()) {
                if (cacheability == TitleCacheability::PartiallyCacheable) {
                    const TitleDynamicLayerAnalysis analysis =
                        analyze_title_dynamic_layers(*title);
                    if (analysis.has_cacheable_prefix) {
                        submitted_cached_frame =
                            title_gpu_render_session_submit_cached_prefix(
                                data->gpu_render_session, *title, cached,
                                data->playhead, analysis.first_dynamic_layer,
                                data->visual_model_revision);
                        if (TitlePreferences::cache_playback_logging_enabled())
                            FXM_LOG_INFO("CachePlayback", QStringLiteral("consumer=source action=%1 title=%2 time=%3 firstDynamicLayer=%4 cacheKey=%5")
                                .arg(submitted_cached_frame ? QStringLiteral("submit-prefix")
                                                           : QStringLiteral("reject-prefix"))
                                .arg(QString::fromStdString(title->id)).arg(data->playhead, 0, 'f', 6)
                                .arg(analysis.first_dynamic_layer).arg(cached.cacheKey()));
                    }
                } else {
                    submitted_cached_frame =
                        title_gpu_render_session_submit_final_frame(
                            data->gpu_render_session, *title, cached,
                            data->visual_model_revision);
                    if (TitlePreferences::cache_playback_logging_enabled())
                        FXM_LOG_INFO("CachePlayback", QStringLiteral("consumer=source action=%1 title=%2 time=%3 cacheKey=%4")
                            .arg(submitted_cached_frame ? QStringLiteral("submit-final")
                                                       : QStringLiteral("reject-final"))
                            .arg(QString::fromStdString(title->id)).arg(data->playhead, 0, 'f', 6).arg(cached.cacheKey()));
                }
                if (!submitted_cached_frame) {
                    cache.rejectFramePayload(title, data->playhead,
                                             data->cached_content_hash);
                    if (playback.cached_frames_only &&
                        !data->first_frame_pending) {
                        /* Once a valid frame has been published, cached-only
                         * playback holds it until the repaired payload arrives. */
                        data->dirty = true;
                        return;
                    }
                    /* A source with no published texture must never remain
                     * permanently transparent. Bootstrap one live poster frame;
                     * subsequent cache misses still hold the published result. */
                }
            } else if (playback.cached_frames_only &&
                       !data->first_frame_pending) {
                /* Keep the last valid GPU texture while the worker prepares the
                 * requested frame. Do not synchronously render on video_tick. */
                data->dirty = true;
                return;
            } else if (playback.cached_frames_only &&
                       data->first_frame_pending &&
                       TitlePreferences::cache_playback_logging_enabled()) {
                FXM_LOG_WARNING("CachePlayback", QStringLiteral(
                    "consumer=source action=bootstrap-live-poster title=%1 time=%2 reason=no-published-cache-frame")
                    .arg(QString::fromStdString(title->id))
                    .arg(data->playhead, 0, 'f', 6));
            }
        }

        if (!submitted_cached_frame) {
            title_gpu_render_session_update(data->gpu_render_session, *title,
                                            data->playhead,
                                            data->visual_model_revision);
        }

        /* Scene-mask layers are auxiliary GPU inputs. They must remain
         * available even when the visible title is supplied by a completed
         * cached frame, but they never force the cached artwork itself to be
         * recomposited. */
        if (!data->scene_masks.empty()) {
            std::vector<std::string> mask_layer_ids;
            mask_layer_ids.reserve(data->scene_masks.size());
            for (const auto &cfg : data->scene_masks) {
                if (!cfg.layer_id.empty() && cfg.surface_layer_id.empty())
                    mask_layer_ids.push_back(cfg.layer_id);
            }
            title_gpu_render_session_prepare_auxiliary_layers(
                data->gpu_render_session, *title, data->playhead,
                data->visual_model_revision,
                mask_layer_ids);
        }
        /* video_tick only prepares the GPU graph. The source becomes clean
         * after video_render proves that the session actually produced and
         * drew a texture. This closes the startup/cache race where a failed
         * first render was marked clean forever. */
        data->dirty = data->first_frame_pending;
    }
}



static void apply_layer_world_transform_gs(const Title &title, const Layer &layer,
                                           double title_time, int /*depth*/ = 0)
{
    const QTransform transform = layer_world_transform_qt(title, layer, title_time);

    /* OBS stores affine basis vectors in matrix4::x/y and translation in
     * matrix4::t.  Apply the complete QTransform in one multiplication rather
     * than decomposing it into translate/rotate/scale: nested non-uniform
     * parent transforms can legitimately produce shear, which a decomposition
     * would silently discard. */
    struct matrix4 affine;
    matrix4_identity(&affine);
    vec4_set(&affine.x,
             static_cast<float>(transform.m11()),
             static_cast<float>(transform.m12()),
             0.0f, static_cast<float>(transform.m13()));
    vec4_set(&affine.y,
             static_cast<float>(transform.m21()),
             static_cast<float>(transform.m22()),
             0.0f, static_cast<float>(transform.m23()));
    vec4_set(&affine.t,
             static_cast<float>(transform.dx()),
             static_cast<float>(transform.dy()),
             0.0f, static_cast<float>(transform.m33()));
    gs_matrix_mul(&affine);
}


/* ══════════════════════════════════════════════════════════════════
 *  GPU-only title compositor
 *
 *  CPU work is limited to producing reusable, transform-neutral layer
 *  rasters (text glyph coverage, vector tessellation and decoded images).
 *  Full-frame composition, transforms, masks, blend modes, stack effects and
 *  temporal accumulation remain in OBS graphics resources.  Editor and live
 *  output share this exact session implementation.
 * ══════════════════════════════════════════════════════════════════ */

/* GPU buffers of the indexed wall and bevel mesh of a solid. */
/* Places a mesh in its layer, applied by the vertex shaders. Extrusion walls
 * are built in layer units and keep the defaults; a 3D Object uploads its unit
 * mesh once and is sized here. */
struct GpuMeshPlacement {
    QVector3D offset {0.0f, 0.0f, 0.0f};
    QVector3D scale {1.0f, 1.0f, 1.0f};
    /* Raster UV = xy + vertex UV * zw. */
    QVector4D uv {0.0f, 0.0f, 1.0f, 1.0f};
    /* A model's triangles grouped by material; empty draws everything. */
    std::vector<fxm::object3d::MeshPart> parts;
};

struct GpuExtrusionBuffers {
    gs_vertbuffer_t *vertices = nullptr;
    gs_indexbuffer_t *indices = nullptr;
    /* Baked ambient occlusion of the solid (R8), or null. */
    gs_texture_t *ao_atlas = nullptr;
    /* Set when the buffers belong to a prebuilt chart frame: releasing a
     * borrowed copy only forgets it. */
    bool borrowed = false;

    explicit operator bool() const { return vertices && indices; }
    /* Draws with the active effect pass. */
    void draw() const
    {
        gs_load_vertexbuffer(vertices);
        gs_load_indexbuffer(indices);
        gs_draw(GS_TRIS, 0, 0);
        gs_load_indexbuffer(nullptr);
        gs_load_vertexbuffer(nullptr);
    }
    /* Draws count indices from first with the active effect pass. */
    void draw_range(std::uint32_t first, std::uint32_t count) const
    {
        if (count == 0)
            return;
        gs_load_vertexbuffer(vertices);
        gs_load_indexbuffer(indices);
        gs_draw(GS_TRIS, first, count);
        gs_load_indexbuffer(nullptr);
        gs_load_vertexbuffer(nullptr);
    }
};

static void release_gpu_extrusion_mesh(GpuExtrusionBuffers &mesh,
                                       std::string &key);

/* ---- Prebuilt chart solids ----
 * While a chart transition or intro runs, the chart's solid changes shape on
 * every frame. It depends only on the layer and the time, so worker threads
 * build the coming frames on the playback cadence, and drawing uses one only
 * when its time matches the frame's time. Everything else is built on the
 * spot, as before. */
struct ChartMeshFrame {
    double time = 0.0;
    double depth = 0.0;
    std::shared_ptr<const fxm::extrusion::IndexedMesh> mesh;
    std::size_t bytes = 0;
    /* Render thread only. */
    GpuExtrusionBuffers gpu;
    QRectF gpu_rect;
    std::size_t gpu_bytes = 0;
};

struct ChartMeshPrebuild {
    /* Layer content fingerprint and simplification level. */
    std::string identity;
    int simplify = 1;
    std::shared_ptr<const Layer> layer;
    std::atomic<bool> cancelled {false};
    /* Latest time drawn; workers skip frames already in the past. */
    std::atomic<double> latest_time {0.0};

    std::mutex mutex; /* guards frames, pending and bytes */
    std::map<std::int64_t, ChartMeshFrame> frames;
    std::unordered_set<std::int64_t> pending;
    std::size_t bytes = 0;

    /* Render thread only. */
    double last_time = -1.0;
    double step = 0.0;
    std::chrono::steady_clock::time_point last_used {};
};

struct ChartMeshJob {
    std::weak_ptr<ChartMeshPrebuild> target;
    double time = 0.0;
    std::int64_t quantum = 0;
};

struct ChartMeshWorkerPool {
    std::mutex mutex;
    std::condition_variable wake;
    std::deque<ChartMeshJob> jobs;
    bool stop = false;
    std::vector<std::thread> threads;
};

static constexpr const char *kGpuFrameBlitEffect = R"(
uniform float4x4 ViewProj;
uniform texture2d image;
sampler_state textureSampler { Filter = Linear; AddressU = Clamp; AddressV = Clamp; };
sampler_state pointSampler { Filter = Point; AddressU = Clamp; AddressV = Clamp; };
struct VertDataIn { float4 pos : POSITION; float2 uv : TEXCOORD0; };
struct VertDataOut { float4 pos : POSITION; float2 uv : TEXCOORD0; };
VertDataOut VSDefault(VertDataIn v)
{
    VertDataOut o;
    o.pos = mul(float4(v.pos.xyz, 1.0), ViewProj);
    o.uv = v.uv;
    return o;
}
float4 PSBlit(VertDataOut v) : TARGET
{
    return image.Sample(textureSampler, v.uv);
}
/* Exact box resolves of a supersampled surface. At 4x, four bilinear taps one
 * source texel off the centre average the sixteen samples. */
uniform float2 sourceTexel;
float4 PSBox3(VertDataOut v) : TARGET
{
    float4 sum = float4(0.0, 0.0, 0.0, 0.0);
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x)
            sum += image.Sample(pointSampler,
                v.uv + float2(float(x), float(y)) * sourceTexel);
    return sum / 9.0;
}
float4 PSBox4(VertDataOut v) : TARGET
{
    return 0.25 * (image.Sample(textureSampler, v.uv + float2(-1.0, -1.0) * sourceTexel) +
        image.Sample(textureSampler, v.uv + float2(1.0, -1.0) * sourceTexel) +
        image.Sample(textureSampler, v.uv + float2(-1.0, 1.0) * sourceTexel) +
        image.Sample(textureSampler, v.uv + float2(1.0, 1.0) * sourceTexel));
}
/* Edge antialiasing of a surface drawn once per canvas pixel (live output).
 * Where the contrast is that of an edge, the pixel is mixed with its
 * neighbour across the edge by the place it has along the edge's step. */
float edge_luma(float2 uv)
{
    float4 c = image.SampleLevel(textureSampler, uv, 0.0);
    return sqrt(max(dot(c.rgb, float3(0.299, 0.587, 0.114)), 0.0)) + c.a * 0.5;
}
float4 PSEdgeSmooth(VertDataOut v) : TARGET
{
    float2 t = sourceTexel;
    float m = edge_luma(v.uv);
    float n = edge_luma(v.uv + float2(0.0, -t.y));
    float s = edge_luma(v.uv + float2(0.0, t.y));
    float w = edge_luma(v.uv + float2(-t.x, 0.0));
    float e = edge_luma(v.uv + float2(t.x, 0.0));
    float low = min(m, min(min(n, s), min(w, e)));
    float high = max(m, max(max(n, s), max(w, e)));
    float range = high - low;
    if (range < max(0.04, high * 0.11))
        return image.SampleLevel(pointSampler, v.uv, 0.0);
    float nw = edge_luma(v.uv + float2(-t.x, -t.y));
    float ne = edge_luma(v.uv + float2(t.x, -t.y));
    float sw = edge_luma(v.uv + float2(-t.x, t.y));
    float se = edge_luma(v.uv + float2(t.x, t.y));
    float across = abs(nw + sw - 2.0 * w) + 2.0 * abs(n + s - 2.0 * m) +
        abs(ne + se - 2.0 * e);
    float along = abs(nw + ne - 2.0 * n) + 2.0 * abs(w + e - 2.0 * m) +
        abs(sw + se - 2.0 * s);
    bool horizontal = across >= along;
    float one = horizontal ? n : w;
    float two = horizontal ? s : e;
    bool first = abs(one - m) >= abs(two - m);
    float other = first ? one : two;
    float2 normal = horizontal ? float2(0.0, t.y) : float2(t.x, 0.0);
    if (first)
        normal = -normal;
    float2 tangent = horizontal ? float2(t.x, 0.0) : float2(0.0, t.y);
    float edge = (m + other) * 0.5;
    float limit = abs(other - m) * 0.25;
    float2 start = v.uv + normal * 0.5;
    float2 back = start;
    float2 ahead = start;
    float backLuma = 0.0;
    float aheadLuma = 0.0;
    bool backDone = false;
    bool aheadDone = false;
    [loop] for (int i = 0; i < 12; ++i) {
        float step = i < 4 ? 1.0 : i < 8 ? 2.0 : 4.0;
        if (!backDone) {
            back -= tangent * step;
            backLuma = edge_luma(back) - edge;
            backDone = abs(backLuma) >= limit;
        }
        if (!aheadDone) {
            ahead += tangent * step;
            aheadLuma = edge_luma(ahead) - edge;
            aheadDone = abs(aheadLuma) >= limit;
        }
        if (backDone && aheadDone)
            break;
    }
    float toBack = horizontal ? (v.uv.x - back.x) : (v.uv.y - back.y);
    float toAhead = horizontal ? (ahead.x - v.uv.x) : (ahead.y - v.uv.y);
    float nearest = min(toBack, toAhead);
    float nearLuma = toBack < toAhead ? backLuma : aheadLuma;
    float blend = 0.0;
    if ((nearLuma < 0.0) != (m - edge < 0.0))
        blend = 0.5 - nearest / max(toBack + toAhead, 0.000001);
    /* Single pixels and lines thinner than a step. */
    float around = (2.0 * (n + s + w + e) + nw + ne + sw + se) / 12.0;
    float spot = saturate(abs(around - m) / range);
    spot = spot * spot * (3.0 - 2.0 * spot);
    blend = max(blend, spot * spot * 0.6);
    return image.SampleLevel(textureSampler, v.uv + normal * blend, 0.0);
}
/* Merges the cached static scene with the live layers of the frame by view
 * depth. Depth 0 means no surface. Premultiplied colour throughout. */
uniform texture2d mergeStaticDepth;
uniform texture2d mergeDynImage;
uniform texture2d mergeDynDepth;
float4 PSDepthMerge(VertDataOut v) : TARGET
{
    float4 statics = image.Sample(pointSampler, v.uv);
    float4 dyn = mergeDynImage.Sample(pointSampler, v.uv);
    float staticDepth = mergeStaticDepth.Sample(pointSampler, v.uv).r;
    float dynDepth = mergeDynDepth.Sample(pointSampler, v.uv).r;
    if (dyn.a <= 0.0 || dynDepth <= 0.0)
        return statics;
    bool dynNearer = staticDepth <= 0.0 ||
        dynDepth <= staticDepth * 1.000001;
    if (dynNearer)
        return dyn + statics * (1.0 - dyn.a);
    return statics + dyn * (1.0 - statics.a);
}
technique DepthMerge { pass { vertex_shader = VSDefault(v); pixel_shader = PSDepthMerge(v); } }
technique EdgeSmooth { pass { vertex_shader = VSDefault(v); pixel_shader = PSEdgeSmooth(v); } }
technique Box3 { pass { vertex_shader = VSDefault(v); pixel_shader = PSBox3(v); } }
technique Box4 { pass { vertex_shader = VSDefault(v); pixel_shader = PSBox4(v); } }
technique Draw
{
    pass
    {
        vertex_shader = VSDefault(v);
        pixel_shader = PSBlit(v);
    }
}
)";

/* The temporal resolve uses the normalized premultiplied shutter exposure
 * directly. A weighted-average alpha is inherently bounded by the maximum
 * sample alpha, so a separate max-coverage texture cannot alter this resolve.
 * Avoiding that redundant texture/pass cuts temporal compositing work without
 * changing the authored shutter exposure. */
/* One pass of the vector motion blur integral. Each row triple is the
 * homography that carries the output texel along its motion vector into an
 * earlier pose of the same moving layer; reads outside the used region of the
 * target are transparent. */
static constexpr const char *kGpuMotionIntegrateEffect = R"(
uniform float4x4 ViewProj;
uniform texture2d image;
uniform float3 rowX1;
uniform float3 rowY1;
uniform float3 rowW1;
uniform float3 rowX2;
uniform float3 rowY2;
uniform float3 rowW2;
uniform float3 rowX3;
uniform float3 rowY3;
uniform float3 rowW3;
uniform float2 uvLimit;
uniform int tapCount;

sampler_state textureSampler {
    Filter = Linear;
    AddressU = Clamp;
    AddressV = Clamp;
};

struct VertDataIn { float4 pos : POSITION; float2 uv : TEXCOORD0; };
struct VertDataOut { float4 pos : POSITION; float2 uv : TEXCOORD0; };

VertDataOut VSDefault(VertDataIn v)
{
    VertDataOut o;
    o.pos = mul(float4(v.pos.xyz, 1.0), ViewProj);
    o.uv = v.uv;
    return o;
}

float4 ReadPose(float2 uv, float3 rowX, float3 rowY, float3 rowW)
{
    float3 p = float3(uv, 1.0);
    float w = dot(rowW, p);
    if (abs(w) < 0.000001)
        return float4(0.0, 0.0, 0.0, 0.0);
    float2 mapped = float2(dot(rowX, p), dot(rowY, p)) / w;
    float2 inside = step(float2(0.0, 0.0), mapped) * step(mapped, uvLimit);
    return image.Sample(textureSampler, mapped) * (inside.x * inside.y);
}

float4 PSIntegrate(VertDataOut v) : TARGET
{
    float4 sum = image.Sample(textureSampler, v.uv);
    if (tapCount > 1)
        sum += ReadPose(v.uv, rowX1, rowY1, rowW1);
    if (tapCount > 2)
        sum += ReadPose(v.uv, rowX2, rowY2, rowW2);
    if (tapCount > 3)
        sum += ReadPose(v.uv, rowX3, rowY3, rowW3);
    return sum / float(tapCount);
}

technique Draw
{
    pass
    {
        vertex_shader = VSDefault(v);
        pixel_shader = PSIntegrate(v);
    }
}
)";

static constexpr const char *kGpuTemporalCompositeEffect = R"(
uniform float4x4 ViewProj;
uniform texture2d accumulatedImage;
uniform texture2d sampleImage;
uniform float sampleWeight;
uniform int hasAccumulated;

sampler_state textureSampler {
    Filter = Linear;
    AddressU = Clamp;
    AddressV = Clamp;
};

struct VertDataIn { float4 pos : POSITION; float2 uv : TEXCOORD0; };
struct VertDataOut { float4 pos : POSITION; float2 uv : TEXCOORD0; };

VertDataOut VSDefault(VertDataIn v)
{
    VertDataOut o;
    o.pos = mul(float4(v.pos.xyz, 1.0), ViewProj);
    o.uv = v.uv;
    return o;
}

float4 PSTemporalComposite(VertDataOut v) : TARGET
{
    float4 result = hasAccumulated != 0
        ? accumulatedImage.Sample(textureSampler, v.uv)
        : float4(0.0, 0.0, 0.0, 0.0);
    result += sampleImage.Sample(textureSampler, v.uv) * sampleWeight;
    result = saturate(result);
    result.rgb = min(result.rgb, float3(result.a, result.a, result.a));
    return result;
}

float4 PSTemporalResolve(VertDataOut v) : TARGET
{
    float4 exposure = accumulatedImage.Sample(textureSampler, v.uv);
    float4 currentFrame = sampleImage.Sample(textureSampler, v.uv);

    /* A shutter exposure is a time average, not alpha-composited history. */
    float exposureAlpha = saturate(exposure.a);
    float wetAlpha = exposureAlpha;
    float3 exposureStraight = exposureAlpha > 0.00001
        ? saturate(exposure.rgb / exposureAlpha)
        : float3(0.0, 0.0, 0.0);
    float4 wet = float4(exposureStraight * wetAlpha, wetAlpha);
    float mixAmount = saturate(sampleWeight);
    float4 result = lerp(currentFrame, wet, mixAmount);
    result = saturate(result);
    result.rgb = min(result.rgb, float3(result.a, result.a, result.a));
    return result;
}

float4 PSTemporalAccumulate(VertDataOut v) : TARGET
{
    float4 result = sampleImage.Sample(textureSampler, v.uv) * sampleWeight;
    result = saturate(result);
    result.rgb = min(result.rgb, float3(result.a, result.a, result.a));
    return result;
}

technique Draw
{
    pass
    {
        vertex_shader = VSDefault(v);
        pixel_shader = PSTemporalComposite(v);
    }
}

technique Resolve
{
    pass
    {
        vertex_shader = VSDefault(v);
        pixel_shader = PSTemporalResolve(v);
    }
}

technique Accumulate
{
    pass
    {
        vertex_shader = VSDefault(v);
        pixel_shader = PSTemporalAccumulate(v);
    }
}
)";

/* Keep the overwhelmingly common unlit path deliberately small.  Compiling the
 * lighting/shadow implementation as part of every layer copy made D3DCompiler
 * spend minutes optimizing code that ordinary 2D titles never execute. */
static constexpr const char *kGpuLayerCopyEffect = R"(
uniform float4x4 ViewProj;
uniform texture2d image;
uniform texture2d transitionMatte;
uniform float weight;
uniform float wipeProgress;
uniform float wipeSoftness;
uniform int wipeDirection;
uniform int transitionType;
uniform int blocksColumns;
uniform int blocksRows;
uniform float randomSeed;
uniform int transitionMatteEnabled;
uniform int imageChannel;
uniform int transitionInvert;
uniform int transitionClockwise;
uniform float2 transitionCenter;
uniform float transitionRotation;
uniform float transitionAspect;
uniform int transitionProfile;
uniform int imageClipEnabled;
uniform float4 imageClipRect;
uniform float4 imageCornerRadii;
uniform float2 imageLogicalSize;
uniform float2 sourceTexelSize;
uniform int imageScaleFilter;
uniform texture2d postProjectionMask;
uniform int postProjectionMaskEnabled;
uniform int postProjectionMaskMode;
sampler_state textureSampler { Filter = Linear; AddressU = Clamp; AddressV = Clamp; };
sampler_state pointSampler { Filter = Point; AddressU = Clamp; AddressV = Clamp; };
struct VertDataIn { float4 pos : POSITION; float2 uv : TEXCOORD0; };
struct VertDataOut { float4 pos : POSITION; float2 uv : TEXCOORD0; float4 clipPos : TEXCOORD1; };
VertDataOut VSDefault(VertDataIn v)
{
    VertDataOut o;
    o.pos = mul(float4(v.pos.xyz, 1.0), ViewProj);
    o.clipPos = o.pos;
    o.uv = v.uv;
    return o;
}
float hash21(float2 p)
{
    p = frac(p * float2(123.34, 456.21));
    p += dot(p, p + 45.32 + randomSeed);
    return frac(p.x * p.y);
}
float directional_wipe(float2 uv, float reveal, float feather)
{
    if (wipeDirection == 2) {
        float edge = 1.0 - reveal;
        return wipeSoftness > 0.000001 ? smoothstep(edge, edge + feather, uv.x) : step(edge, uv.x);
    }
    if (wipeDirection == 3) {
        float edge = 1.0 - reveal;
        return wipeSoftness > 0.000001 ? smoothstep(edge, edge + feather, uv.y) : step(edge, uv.y);
    }
    if (wipeDirection == 4)
        return wipeSoftness > 0.000001 ? 1.0 - smoothstep(reveal - feather, reveal, uv.y) : 1.0 - step(reveal, uv.y);
    return wipeSoftness > 0.000001 ? 1.0 - smoothstep(reveal - feather, reveal, uv.x) : 1.0 - step(reveal, uv.x);
}
float transition_alpha(float2 uv)
{
    float reveal = clamp(wipeProgress, 0.0, 1.0);
    if (reveal >= 0.999999)
        return 1.0;
    float feather = max(wipeSoftness, 0.000001);
    float alpha = 1.0;
    if (transitionType == 14) {
        float2 grid = float2(max(blocksColumns, 1), max(blocksRows, 1));
        float threshold = hash21(floor(uv * grid));
        if (transitionInvert != 0) threshold = 1.0 - threshold;
        alpha = wipeSoftness > 0.000001 ? smoothstep(threshold - feather, threshold + feather, reveal) : step(threshold, reveal);
    } else if (transitionType == 15) {
        float matte = uv.x;
        if (transitionMatteEnabled != 0) {
            float4 m = transitionMatte.Sample(textureSampler, uv);
            if (imageChannel == 1) matte = m.a;
            else if (imageChannel == 2) matte = m.r;
            else if (imageChannel == 3) matte = m.g;
            else if (imageChannel == 4) matte = m.b;
            else matte = dot(m.rgb, float3(0.2126, 0.7152, 0.0722));
        }
        if (transitionInvert != 0) matte = 1.0 - matte;
        alpha = smoothstep(matte - feather, matte + feather, reveal);
    } else if (transitionType == 16) {
        float2 p = uv - transitionCenter;
        float angle = frac(atan2(p.y, p.x) / 6.28318530718 + 1.5 + transitionRotation / 360.0);
        if (transitionClockwise == 0) angle = 1.0 - angle;
        if (transitionInvert != 0) angle = 1.0 - angle;
        alpha = smoothstep(angle - feather, angle + feather, reveal);
    } else if (transitionType == 17) {
        float2 p = (uv - transitionCenter) * 2.0;
        p.x *= max(transitionAspect, 0.01);
        float d = length(p) / 1.41421356;
        if (transitionProfile == 1) d = max(abs(p.x), abs(p.y));
        else if (transitionProfile == 2) d = (abs(p.x) + abs(p.y)) * 0.5;
        d = clamp(d, 0.0, 1.0);
        if (transitionInvert != 0) d = 1.0 - d;
        alpha = smoothstep(d - feather, d + feather, reveal);
    } else if (transitionType == 18) {
        float2 p = uv - transitionCenter;
        float radians = transitionRotation * 0.01745329252;
        float2 q = float2(p.x * cos(radians) - p.y * sin(radians), p.x * sin(radians) + p.y * cos(radians));
        q.x *= max(transitionAspect, 0.01);
        float matte = q.x + 0.5;
        if (transitionProfile == 1) matte = length(q) * 1.41421356;
        else if (transitionProfile == 2) matte = abs(q.x) + abs(q.y);
        matte = clamp(matte, 0.0, 1.0);
        if (transitionInvert != 0) matte = 1.0 - matte;
        alpha = smoothstep(matte - feather, matte + feather, reveal);
    } else if (wipeDirection != 0) {
        alpha = directional_wipe(uv, reveal, feather);
    }
    return clamp(alpha, 0.0, 1.0);
}
float rounded_box_alpha(float2 p, float4 rect, float4 radii)
{
    float2 rectMin = rect.xy;
    float2 rectMax = rect.xy + rect.zw;
    if (p.x < rectMin.x || p.y < rectMin.y || p.x > rectMax.x || p.y > rectMax.y)
        return 0.0;
    float2 local = p - rectMin;
    float2 size = max(rect.zw, float2(0.0001, 0.0001));
    float maxRadius = min(size.x, size.y) * 0.5;
    float4 r = clamp(radii, 0.0, maxRadius);
    float radius = 0.0;
    float2 center = float2(0.0, 0.0);
    if (local.x <= r.x && local.y <= r.x) { radius = r.x; center = float2(radius, radius); }
    else if (local.x >= size.x - r.y && local.y <= r.y) { radius = r.y; center = float2(size.x - radius, radius); }
    else if (local.x >= size.x - r.z && local.y >= size.y - r.z) { radius = r.z; center = float2(size.x - radius, size.y - radius); }
    else if (local.x <= r.w && local.y >= size.y - r.w) { radius = r.w; center = float2(radius, size.y - radius); }
    else return 1.0;
    if (radius <= 0.0001) return 1.0;
    return 1.0 - smoothstep(max(0.0, radius - 1.0), radius + 1.0, length(local - center));
}
float projected_mask_alpha(VertDataOut v)
{
    if (postProjectionMaskEnabled == 0 || abs(v.clipPos.w) <= 0.000001)
        return 1.0;
    float2 ndc = v.clipPos.xy / v.clipPos.w;
    float2 screenUv = float2(ndc.x * 0.5 + 0.5, 1.0 - (ndc.y * 0.5 + 0.5));
    float4 m = postProjectionMask.Sample(textureSampler, clamp(screenUv, 0.0, 1.0));
    float value = m.a;
    if (postProjectionMaskMode == 3 || postProjectionMaskMode == 4) {
        float3 straight = m.a > 0.000001 ? m.rgb / m.a : float3(0.0, 0.0, 0.0);
        value = dot(straight, float3(0.2126, 0.7152, 0.0722)) * m.a;
    }
    if (postProjectionMaskMode == 2 || postProjectionMaskMode == 4 || postProjectionMaskMode == 6)
        value = 1.0 - value;
    return clamp(value, 0.0, 1.0);
}
float cubic_weight(float x)
{
    x = abs(x);
    float x2 = x * x;
    float x3 = x2 * x;
    if (x <= 1.0) return 1.5 * x3 - 2.5 * x2 + 1.0;
    if (x < 2.0) return -0.5 * x3 + 2.5 * x2 - 4.0 * x + 2.0;
    return 0.0;
}
float sinc_approx(float x)
{
    x = abs(x);
    if (x < 0.0001) return 1.0;
    float pix = 3.14159265359 * x;
    return sin(pix) / pix;
}
float lanczos_weight(float x)
{
    x = abs(x);
    if (x >= 3.0) return 0.0;
    return sinc_approx(x) * sinc_approx(x / 3.0);
}
float4 sample_cubic(float2 uv)
{
    float2 texel = max(sourceTexelSize, float2(0.000001, 0.000001));
    float2 size = 1.0 / texel;
    float2 pixel = uv * size - 0.5;
    float2 base = floor(pixel);
    float2 f = pixel - base;
    float4 sum = float4(0.0, 0.0, 0.0, 0.0);
    float total = 0.0;
    for (int y = -1; y <= 2; ++y) {
        float wy = cubic_weight(float(y) - f.y);
        for (int x = -1; x <= 2; ++x) {
            float w = cubic_weight(float(x) - f.x) * wy;
            sum += image.Sample(pointSampler, clamp((base + float2(x, y) + 0.5) * texel, 0.0, 1.0)) * w;
            total += w;
        }
    }
    return total > 0.000001 ? sum / total : image.Sample(textureSampler, uv);
}
float4 sample_lanczos(float2 uv)
{
    float2 texel = max(sourceTexelSize, float2(0.000001, 0.000001));
    float2 size = 1.0 / texel;
    float2 pixel = uv * size - 0.5;
    float2 base = floor(pixel);
    float2 f = pixel - base;
    float4 sum = float4(0.0, 0.0, 0.0, 0.0);
    float total = 0.0;
    for (int y = -2; y <= 3; ++y) {
        float wy = lanczos_weight(float(y) - f.y);
        for (int x = -2; x <= 3; ++x) {
            float w = lanczos_weight(float(x) - f.x) * wy;
            sum += image.Sample(pointSampler, clamp((base + float2(x, y) + 0.5) * texel, 0.0, 1.0)) * w;
            total += w;
        }
    }
    return total > 0.000001 ? sum / total : image.Sample(textureSampler, uv);
}
float4 sample_scaled_image(float2 uv)
{
    if (imageScaleFilter == 0) return image.Sample(pointSampler, uv);
    if (imageScaleFilter == 2) return sample_cubic(uv);
    if (imageScaleFilter == 3) return sample_lanczos(uv);
    return image.Sample(textureSampler, uv);
}
float4 layer_color(VertDataOut v)
{
    float clipAlpha = 1.0;
    if (imageClipEnabled != 0)
        clipAlpha = rounded_box_alpha(v.uv * imageLogicalSize, imageClipRect, imageCornerRadii);
    return sample_scaled_image(v.uv) *
        (weight * transition_alpha(v.uv) * clipAlpha * projected_mask_alpha(v));
}
float4 PSLayer(VertDataOut v) : TARGET { return layer_color(v); }
/* x: write view depth instead of colour; y: orthographic; z, w: near, far. */
uniform float4 depthOutput;
float4 view_depth(float4 clipPos)
{
    float distanceValue = depthOutput.y > 0.5
        ? lerp(depthOutput.z, depthOutput.w, saturate(clipPos.z / clipPos.w))
        : abs(clipPos.w);
    return float4(distanceValue, 0.0, 0.0, depthOutput.x > 1.5 ? 0.0 : 1.0);
}
float4 PSDepthLayer(VertDataOut v) : TARGET
{
    float4 color = layer_color(v);
    if (depthOutput.x > 0.5) {
        if ((color.a - 0.5) < 0.0) discard;
        return view_depth(v.clipPos);
    }
    if ((color.a - 0.0039215686) < 0.0) discard;
    return color;
}
technique Draw { pass { vertex_shader = VSDefault(v); pixel_shader = PSLayer(v); } }
technique DepthDraw { pass { vertex_shader = VSDefault(v); pixel_shader = PSDepthLayer(v); } }
)";

static constexpr const char *kGpuLitLayerCopyEffect = R"(
uniform float4x4 ViewProj;
uniform texture2d image;
uniform texture2d transitionMatte;
uniform float weight;
uniform float wipeProgress;
uniform float wipeSoftness;
uniform int wipeDirection;
uniform int transitionType;
uniform int blocksColumns;
uniform int blocksRows;
uniform float randomSeed;
uniform int transitionMatteEnabled;
uniform int imageChannel;
uniform int transitionInvert;
uniform int transitionClockwise;
uniform float2 transitionCenter;
uniform float transitionRotation;
uniform float transitionAspect;
uniform int transitionProfile;
uniform int imageClipEnabled;
uniform float4 imageClipRect;
uniform float4 imageCornerRadii;
uniform float2 imageLogicalSize;
uniform float2 sourceTexelSize;
uniform int imageScaleFilter;
uniform texture2d postProjectionMask;
uniform int postProjectionMaskEnabled;
uniform int postProjectionMaskMode;

/* Opt-in planar PBR lighting.  The four explicit
 * light slots keep the effect portable across OBS' D3D11, OpenGL and Metal
 * shader translators, which have historically differed in dynamic uniform
 * array handling. */
uniform int lightingEnabled;
uniform float3 planeOrigin;
uniform float3 planeAxisU;
uniform float3 planeAxisV;
uniform float3 worldNormal;
uniform float3 cameraWorldPosition;
uniform float4 materialPrimary;       /* specular level, shadeless */
uniform float4 materialPbr;           /* metallic, roughness, unused, emissive intensity */
uniform float4 materialEmissive;      /* straight RGBA; alpha scales emission */
uniform float3 environmentUniform;   /* environment without a map */
/* Image-based lighting from the title's equirectangular environment map. The
 * mapping must match fxm::environment (environment-map.h). */
uniform texture2d environmentRadiance;
/* Without material maps this is the irradiance map itself. With maps it is an
 * atlas of 4x2 square tiles: diffuse, specular, normal, surface (unused,
 * roughness, metallic) and the irradiance as RGBM. One texture keeps the
 * effect within the texture units libobs tracks. */
uniform texture2d materialAtlas;
uniform float4 materialAtlasInfo;    /* tile size, max LOD, atlas active */
uniform float4 materialMapFlags;     /* diffuse, specular, roughness, metallic */
uniform float4 materialMapFlags2;    /* normal, emission, normal strength, emission strength */
uniform float4 materialMapTransform; /* raster UV to layer box: offset, scale */
uniform float selfShadowId;          /* caster ignored by this receiver */
uniform float4 depthOutput;          /* write view depth; ortho; near; far */
uniform int environmentMapEnabled;
uniform float4 environmentMapParams;  /* rotation (turns), max LOD */
uniform float3 environmentMapTint;    /* colour * intensity * exposure */
uniform texture2d shadowMap0;
uniform int shadowEnabled0;
uniform int shadowKind0;
uniform float4x4 shadowViewProj0;
uniform float3 shadowLightPosition0;
uniform float4 shadowBasisRightCenterX0;
uniform float4 shadowBasisUpCenterY0;
uniform float3 shadowBasisForward0;
uniform float shadowNear0;
uniform float shadowFar0;
uniform float2 shadowProjectionSpan0;
uniform float shadowDarkness0;
uniform float shadowBias0;
uniform float shadowSoftness0;
uniform float2 shadowTexelSize0;
uniform texture2d shadowMap1;
uniform int shadowEnabled1;
uniform int shadowKind1;
uniform float4x4 shadowViewProj1;
uniform float3 shadowLightPosition1;
uniform float4 shadowBasisRightCenterX1;
uniform float4 shadowBasisUpCenterY1;
uniform float3 shadowBasisForward1;
uniform float shadowNear1;
uniform float shadowFar1;
uniform float2 shadowProjectionSpan1;
uniform float shadowDarkness1;
uniform float shadowBias1;
uniform float shadowSoftness1;
uniform float2 shadowTexelSize1;
uniform texture2d shadowMap2;
uniform int shadowEnabled2;
uniform int shadowKind2;
uniform float4x4 shadowViewProj2;
uniform float3 shadowLightPosition2;
uniform float4 shadowBasisRightCenterX2;
uniform float4 shadowBasisUpCenterY2;
uniform float3 shadowBasisForward2;
uniform float shadowNear2;
uniform float shadowFar2;
uniform float2 shadowProjectionSpan2;
uniform float shadowDarkness2;
uniform float shadowBias2;
uniform float shadowSoftness2;
uniform float2 shadowTexelSize2;
uniform texture2d shadowMap3;
uniform int shadowEnabled3;
uniform int shadowKind3;
uniform float4x4 shadowViewProj3;
uniform float3 shadowLightPosition3;
uniform float4 shadowBasisRightCenterX3;
uniform float4 shadowBasisUpCenterY3;
uniform float3 shadowBasisForward3;
uniform float shadowNear3;
uniform float shadowFar3;
uniform float2 shadowProjectionSpan3;
uniform float shadowDarkness3;
uniform float shadowBias3;
uniform float shadowSoftness3;
uniform float2 shadowTexelSize3;
uniform float4 lightPositionType0;
uniform float4 lightDirectionIntensity0;
uniform float4 lightColorEnabled0;
uniform float4 lightParams0;
uniform float lightSourceSize0;
uniform int lightFalloff0;
uniform float4 lightPositionType1;
uniform float4 lightDirectionIntensity1;
uniform float4 lightColorEnabled1;
uniform float4 lightParams1;
uniform float lightSourceSize1;
uniform int lightFalloff1;
uniform float4 lightPositionType2;
uniform float4 lightDirectionIntensity2;
uniform float4 lightColorEnabled2;
uniform float4 lightParams2;
uniform float lightSourceSize2;
uniform int lightFalloff2;
uniform float4 lightPositionType3;
uniform float4 lightDirectionIntensity3;
uniform float4 lightColorEnabled3;
uniform float4 lightParams3;
uniform float lightSourceSize3;
uniform int lightFalloff3;
/*FXM_IES_BEGIN*/
/* IES profiles of the light slots: 16 x 64 samples each, around the light's
 * direction and along it, two of 12 bits in a number. As constants, because no
 * texture unit is left. iesAcross: horizontal angle 0, and whether there is a
 * profile; iesSpan: the first and last angle from the direction, radians. */
uniform float4 iesTable[512];
uniform float4 iesAcross0;
uniform float4 iesAcross1;
uniform float4 iesAcross2;
uniform float4 iesAcross3;
uniform float4 iesSpan0;
uniform float4 iesSpan1;
uniform float4 iesSpan2;
uniform float4 iesSpan3;
/*FXM_IES_END*/
sampler_state textureSampler { Filter = Linear; AddressU = Clamp; AddressV = Clamp; };
sampler_state pointSampler { Filter = Point; AddressU = Clamp; AddressV = Clamp; };
sampler_state environmentSampler { Filter = Linear; AddressU = Wrap; AddressV = Clamp; };
struct VertDataIn { float4 pos : POSITION; float2 uv : TEXCOORD0; };
struct VertDataOut { float4 pos : POSITION; float2 uv : TEXCOORD0; float4 clipPos : TEXCOORD1; };
float2 environment_uv(float3 direction)
{
    float3 d = normalize(direction);
    float u = atan2(d.x, d.z) / 6.28318530718 + 0.5 + environmentMapParams.x;
    float v = acos(clamp(-d.y, -1.0, 1.0)) / 3.14159265359;
    return float2(u - floor(u), v);
}
VertDataOut VSDefault(VertDataIn v)
{
    VertDataOut o;
    o.pos = mul(float4(v.pos.xyz, 1.0), ViewProj);
    o.clipPos = o.pos;
    o.uv = v.uv;
    return o;
}
float hash21(float2 p)
{
    p = frac(p * float2(123.34, 456.21));
    p += dot(p, p + 45.32 + randomSeed);
    return frac(p.x * p.y);
}
float directional_wipe(float2 uv, float reveal, float feather)
{
    if (wipeDirection == 2) {
        float edge = 1.0 - reveal;
        return wipeSoftness > 0.000001 ? smoothstep(edge, edge + feather, uv.x) : step(edge, uv.x);
    }
    if (wipeDirection == 3) {
        float edge = 1.0 - reveal;
        return wipeSoftness > 0.000001 ? smoothstep(edge, edge + feather, uv.y) : step(edge, uv.y);
    }
    if (wipeDirection == 4)
        return wipeSoftness > 0.000001 ? 1.0 - smoothstep(reveal - feather, reveal, uv.y) : 1.0 - step(reveal, uv.y);
    return wipeSoftness > 0.000001 ? 1.0 - smoothstep(reveal - feather, reveal, uv.x) : 1.0 - step(reveal, uv.x);
}
float transition_alpha(float2 uv)
{
    float reveal = clamp(wipeProgress, 0.0, 1.0);
    if (reveal >= 0.999999)
        return 1.0;
    float feather = max(wipeSoftness, 0.000001);
    float alpha = 1.0;
    if (transitionType == 14) {
        float2 grid = float2(max(blocksColumns, 1), max(blocksRows, 1));
        float2 cell = floor(uv * grid);
        float threshold = hash21(cell);
        if (transitionInvert != 0) threshold = 1.0 - threshold;
        alpha = wipeSoftness > 0.000001 ? smoothstep(threshold - feather, threshold + feather, reveal) : step(threshold, reveal);
    } else if (transitionType == 15) {
        float matte = uv.x;
        if (transitionMatteEnabled != 0) {
            float4 m = transitionMatte.Sample(textureSampler, uv);
            if (imageChannel == 1) matte = m.a;
            else if (imageChannel == 2) matte = m.r;
            else if (imageChannel == 3) matte = m.g;
            else if (imageChannel == 4) matte = m.b;
            else matte = dot(m.rgb, float3(0.2126, 0.7152, 0.0722));
        }
        if (transitionInvert != 0) matte = 1.0 - matte;
        alpha = smoothstep(matte - feather, matte + feather, reveal);
    } else if (transitionType == 16) {
        float2 p = uv - transitionCenter;
        float angle = atan2(p.y, p.x) / 6.28318530718 + 0.5 + transitionRotation / 360.0;
        angle = frac(angle + 1.0);
        if (transitionClockwise == 0) angle = 1.0 - angle;
        if (transitionInvert != 0) angle = 1.0 - angle;
        alpha = smoothstep(angle - feather, angle + feather, reveal);
    } else if (transitionType == 17) {
        float2 p = (uv - transitionCenter) * 2.0;
        p.x *= max(transitionAspect, 0.01);
        float distanceValue = length(p) / 1.41421356;
        if (transitionProfile == 1) distanceValue = max(abs(p.x), abs(p.y));
        else if (transitionProfile == 2) distanceValue = (abs(p.x) + abs(p.y)) * 0.5;
        distanceValue = clamp(distanceValue, 0.0, 1.0);
        if (transitionInvert != 0) distanceValue = 1.0 - distanceValue;
        alpha = smoothstep(distanceValue - feather, distanceValue + feather, reveal);
    } else if (transitionType == 18) {
        float2 p = uv - transitionCenter;
        float radians = transitionRotation * 0.01745329252;
        float2 q = float2(p.x * cos(radians) - p.y * sin(radians), p.x * sin(radians) + p.y * cos(radians));
        q.x *= max(transitionAspect, 0.01);
        float matte = q.x + 0.5;
        if (transitionProfile == 1) matte = length(q) * 1.41421356;
        else if (transitionProfile == 2) matte = (abs(q.x) + abs(q.y));
        matte = clamp(matte, 0.0, 1.0);
        if (transitionInvert != 0) matte = 1.0 - matte;
        alpha = smoothstep(matte - feather, matte + feather, reveal);
    } else if (wipeDirection != 0) {
        alpha = directional_wipe(uv, reveal, feather);
    }
    return clamp(alpha, 0.0, 1.0);
}
float rounded_box_alpha(float2 p, float4 rect, float4 radii)
{
    float2 rectMin = rect.xy;
    float2 rectMax = rect.xy + rect.zw;
    if (p.x < rectMin.x || p.y < rectMin.y || p.x > rectMax.x || p.y > rectMax.y)
        return 0.0;
    float2 local = p - rectMin;
    float2 size = max(rect.zw, float2(0.0001, 0.0001));
    float maxRadius = min(size.x, size.y) * 0.5;
    float4 clampedRadii = clamp(radii, 0.0, maxRadius);
    float radius = 0.0;
    float2 center = float2(0.0, 0.0);
    if (local.x <= clampedRadii.x && local.y <= clampedRadii.x) { radius = clampedRadii.x; center = float2(radius, radius); }
    else if (local.x >= size.x - clampedRadii.y && local.y <= clampedRadii.y) { radius = clampedRadii.y; center = float2(size.x - radius, radius); }
    else if (local.x >= size.x - clampedRadii.z && local.y >= size.y - clampedRadii.z) { radius = clampedRadii.z; center = float2(size.x - radius, size.y - radius); }
    else if (local.x <= clampedRadii.w && local.y >= size.y - clampedRadii.w) { radius = clampedRadii.w; center = float2(radius, size.y - radius); }
    else return 1.0;
    if (radius <= 0.0001) return 1.0;
    return 1.0 - smoothstep(max(0.0, radius - 1.0), radius + 1.0, length(local - center));
}
float projected_mask_alpha(VertDataOut v)
{
    if (postProjectionMaskEnabled == 0 || abs(v.clipPos.w) <= 0.000001)
        return 1.0;
    float2 ndc = v.clipPos.xy / v.clipPos.w;
    float2 screenUv = float2(ndc.x * 0.5 + 0.5, 1.0 - (ndc.y * 0.5 + 0.5));
    float4 m = postProjectionMask.Sample(textureSampler, clamp(screenUv, 0.0, 1.0));
    float value = m.a;
    if (postProjectionMaskMode == 3 || postProjectionMaskMode == 4) {
        float3 straight = m.a > 0.000001 ? m.rgb / m.a : float3(0.0, 0.0, 0.0);
        value = dot(straight, float3(0.2126, 0.7152, 0.0722)) * m.a;
    }
    if (postProjectionMaskMode == 2 || postProjectionMaskMode == 4 ||
        postProjectionMaskMode == 6)
        value = 1.0 - value;
    return clamp(value, 0.0, 1.0);
}
float cubic_weight(float x)
{
    x = abs(x);
    float x2 = x * x;
    float x3 = x2 * x;
    /* Catmull-Rom cubic.  It is sharp enough for editor/live previews and
     * stays fully on the GPU, avoiding the old CPU QImage/Cairo resample path
     * during interactive box scaling. */
    if (x <= 1.0)
        return 1.5 * x3 - 2.5 * x2 + 1.0;
    if (x < 2.0)
        return -0.5 * x3 + 2.5 * x2 - 4.0 * x + 2.0;
    return 0.0;
}
float sinc_approx(float x)
{
    x = abs(x);
    if (x < 0.0001)
        return 1.0;
    float pix = 3.14159265359 * x;
    return sin(pix) / pix;
}
float lanczos_weight(float x)
{
    x = abs(x);
    if (x >= 3.0)
        return 0.0;
    return sinc_approx(x) * sinc_approx(x / 3.0);
}
float4 sample_cubic(float2 uv)
{
    float2 texel = max(sourceTexelSize, float2(0.000001, 0.000001));
    float2 size = 1.0 / texel;
    float2 pixel = uv * size - 0.5;
    float2 base = floor(pixel);
    float2 f = pixel - base;
    float4 sum = float4(0.0, 0.0, 0.0, 0.0);
    float total = 0.0;
    for (int y = -1; y <= 2; ++y) {
        float wy = cubic_weight(float(y) - f.y);
        for (int x = -1; x <= 2; ++x) {
            float wx = cubic_weight(float(x) - f.x);
            float w = wx * wy;
            float2 tap = (base + float2(x, y) + 0.5) * texel;
            sum += image.Sample(pointSampler, clamp(tap, 0.0, 1.0)) * w;
            total += w;
        }
    }
    return total > 0.000001 ? sum / total : image.Sample(textureSampler, uv);
}
float4 sample_lanczos(float2 uv)
{
    float2 texel = max(sourceTexelSize, float2(0.000001, 0.000001));
    float2 size = 1.0 / texel;
    float2 pixel = uv * size - 0.5;
    float2 base = floor(pixel);
    float2 f = pixel - base;
    float4 sum = float4(0.0, 0.0, 0.0, 0.0);
    float total = 0.0;
    for (int y = -2; y <= 3; ++y) {
        float wy = lanczos_weight(float(y) - f.y);
        for (int x = -2; x <= 3; ++x) {
            float wx = lanczos_weight(float(x) - f.x);
            float w = wx * wy;
            float2 tap = (base + float2(x, y) + 0.5) * texel;
            sum += image.Sample(pointSampler, clamp(tap, 0.0, 1.0)) * w;
            total += w;
        }
    }
    return total > 0.000001 ? sum / total : image.Sample(textureSampler, uv);
}
float4 sample_scaled_image(float2 uv)
{
    if (imageScaleFilter == 0)
        return image.Sample(pointSampler, uv);
    if (imageScaleFilter == 2)
        return sample_cubic(uv);
    if (imageScaleFilter == 3)
        return sample_lanczos(uv);
    return image.Sample(textureSampler, uv);
}
)"
R"(float light_distance_attenuation(float distanceValue, float startDistance,
                                 float falloffDistance, int falloffMode)
{
    if (falloffMode == 0)
        return 1.0;
    float normalizedDistance = max(distanceValue - max(startDistance, 0.0), 0.0) /
        max(falloffDistance, 0.0001);
    if (falloffMode == 1)
        return clamp(1.0 - normalizedDistance, 0.0, 1.0);
    /* A normalized inverse-square curve is physically shaped while remaining
     * useful in title-sized coordinate systems where true candela units would
     * make legacy pixel distances impractical. */
    return 1.0 / (1.0 + 4.0 * normalizedDistance * normalizedDistance);
}
float3 fresnel_reflectance(float3 f0, float cosine)
{
    float fresnel = pow(1.0 - saturate(cosine), 5.0);
    return f0 + (saturate(dot(f0, float3(16.7, 16.7, 16.7))) - f0) * fresnel;
}
/* Karis' fit of the split-sum environment BRDF. */
float3 environment_brdf(float3 f0, float roughness, float nDotV)
{
    float rx = 1.0 - roughness;
    float ry = 0.0425 - 0.0275 * roughness;
    float a004 = min(rx * rx, exp2(-9.28 * nDotV)) * rx + ry;
    float scale = -1.04 * a004 + 1.04 - 0.572 * roughness;
    float bias = 1.04 * a004 - 0.04 + 0.022 * roughness;
    return f0 * scale +
        max(bias, 0.0) * saturate(dot(f0, float3(16.7, 16.7, 16.7)));
}
/*FXM_IES_BEGIN*/
float ies_sample(int slot, int around, int along)
{
    int at = (slot * 16 + around) * 64 + along;
    float4 four = iesTable[at / 8];
    int rest = at % 8;
    float two = rest < 2 ? four.x : rest < 4 ? four.y : rest < 6 ? four.z : four.w;
    float first = floor(two / 4096.0);
    return (rest % 2 == 0 ? first : two - first * 4096.0) / 4095.0;
}
float ies_share(int slot, float4 across, float4 span, float3 lightPosition,
                float3 axis, float3 worldPosition)
{
    float result = 1.0;
    /* A real branch: lights without a profile skip the whole lookup. */
    [branch] if (across.w > 0.5) {
        float3 away = normalize(worldPosition - lightPosition);
        float along = (acos(clamp(dot(away, axis), -1.0, 1.0)) - span.x) /
            max(span.y - span.x, 0.00001);
        float turn = atan2(dot(away, cross(axis, across.xyz)),
                           dot(away, across.xyz)) / 6.28318530718;
        float2 at = float2(frac(turn + 1.0) * 16.0, saturate(along) * 63.0);
        int x0 = int(at.x) % 16;
        int x1 = (x0 + 1) % 16;
        int y0 = int(at.y);
        int y1 = min(y0 + 1, 63);
        float2 share = frac(at);
        result = along < 0.0 || along > 1.0 ? 0.0 : lerp(
            lerp(ies_sample(slot, x0, y0), ies_sample(slot, x0, y1), share.y),
            lerp(ies_sample(slot, x1, y0), ies_sample(slot, x1, y1), share.y),
            share.x);
    }
    return result;
}
/*FXM_IES_END*/
void accumulate_light(float4 positionType, float4 directionIntensity,
                      float4 colorEnabled, float4 lightParams,
                      float sourceSize, int falloffMode, float lightVisibility,
                      float3 worldPosition, float3 normal, float3 viewDirection,
                      float roughness, float3 f0,
                      inout float3 diffuseLight, inout float3 specularLight,
                      inout float3 ambientLight)
{
    if (colorEnabled.a < 0.5 || directionIntensity.a <= 0.000001)
        return;
    int lightType = int(positionType.w + 0.5);
    float3 lightColor = max(colorEnabled.rgb, float3(0.0, 0.0, 0.0));
    float intensity = max(directionIntensity.a, 0.0);
    if (lightType == 0) {
        ambientLight += lightColor * intensity;
        return;
    }

    float3 toLight = positionType.xyz - worldPosition;
    float distanceValue = max(length(toLight), 0.0001);
    float3 lightDirection = toLight / distanceValue;
    float attenuation = 1.0;
    if (lightType == 3) {
        /* Parallel light direction stores the direction in which rays travel. */
        lightDirection = normalize(-directionIntensity.xyz);
    } else {
        attenuation = light_distance_attenuation(
            distanceValue, lightParams.x, lightParams.y, falloffMode);
    }
    if (lightType == 2) {
        float3 fromLight = normalize(worldPosition - positionType.xyz);
        float coneCosine = dot(normalize(directionIntensity.xyz), fromLight);
        attenuation *= smoothstep(lightParams.z, lightParams.w, coneCosine);
    }
    /* A finite emitter broadens the lighting terminator and specular lobe.
     * Point/spot size is expressed in scene units; parallel lights use the
     * same control as a small angular extent. Zero exactly preserves the
     * historical punctual-light response. */
    float sourceAngular = lightType == 3
        ? clamp(max(sourceSize, 0.0) / 1000.0, 0.0, 1.0)
        : clamp(max(sourceSize, 0.0) / distanceValue, 0.0, 1.0);
    float rawNDotL = dot(normal, lightDirection);
    /* Lambert response, rounded only inside the emitter's angular extent. */
    float nDotL = max(rawNDotL, 0.0);
    if (sourceAngular > 0.000001 && abs(rawNDotL) < sourceAngular) {
        float wrapped = rawNDotL + sourceAngular;
        nDotL = wrapped * wrapped / (4.0 * sourceAngular);
    }
    if (nDotL <= 0.000001 || attenuation <= 0.000001)
        return;

    float3 radiance = lightColor * intensity * attenuation *
        clamp(lightVisibility, 0.0, 1.0);
    float3 halfVector = normalize(lightDirection + viewDirection);
    float3 reflectance = fresnel_reflectance(
        f0, dot(viewDirection, halfVector));
    diffuseLight += radiance * nDotL * (1.0 - reflectance);
    /* GGX with Smith visibility. Light intensity 1 lights a matte white
     * surface to white, so the lobe carries the matching factor of pi. */
    float effectiveRoughness = clamp(roughness + sourceAngular, 0.02, 1.0);
    float alpha = max(effectiveRoughness * effectiveRoughness, 0.002);
    float a2 = alpha * alpha;
    float nDotH = saturate(dot(normal, halfVector));
    float denominator = nDotH * nDotH * (a2 - 1.0) + 1.0;
    float nDotV = max(dot(normal, viewDirection), 0.0001);
    float visibility = 0.5 / max(
        nDotL * sqrt(nDotV * nDotV * (1.0 - a2) + a2) +
        nDotV * sqrt(nDotL * nDotL * (1.0 - a2) + a2), 0.0001);
    specularLight += radiance * nDotL * visibility * reflectance *
        (a2 / max(denominator * denominator, 0.0000001));
}
)"
R"(float2 sample_shadow_texel(int shadowIndex, float2 uv)
{
    if (shadowIndex == 0)
        return shadowMap0.SampleLevel(pointSampler, uv, 0.0).rg;
    if (shadowIndex == 1)
        return shadowMap1.SampleLevel(pointSampler, uv, 0.0).rg;
    if (shadowIndex == 2)
        return shadowMap2.SampleLevel(pointSampler, uv, 0.0).rg;
    return shadowMap3.SampleLevel(pointSampler, uv, 0.0).rg;
}
/* The map keeps the nearest caster and its id. A layer without Self Shadow
 * treats texels it wrote itself as empty. */
float sample_shadow_depth(int shadowIndex, float2 uv)
{
    float2 texel = sample_shadow_texel(shadowIndex, uv);
    if (selfShadowId > 0.5 && abs(texel.y - selfShadowId) < 0.5)
        return 1.0;
    return texel.x;
}
float sample_planar_shadow_depth(int shadowIndex, float2 uv)
{
    /* Samples outside a Spot/Parallel map see the cleared far plane. Clamping
     * them to an occupied edge texel stretches isolated dark bands across the
     * receiver when a soft kernel crosses the fitted projection bounds. */
    if (uv.x <= 0.0 || uv.y <= 0.0 || uv.x >= 1.0 || uv.y >= 1.0)
        return 1.0;
    return sample_shadow_depth(shadowIndex, uv);
}
/* Evenly spaced (Vogel) disk. The pattern is fixed, so it cannot crawl while
 * geometry moves. */
float2 shadow_disk_offset(int sampleIndex, int sampleCount)
{
    float radius = sqrt((float(sampleIndex) + 0.5) / float(sampleCount));
    float angle = float(sampleIndex) * 2.39996323;
    return float2(cos(angle), sin(angle)) * radius;
}
/* Wider kernels take more taps, so neighbouring taps stay close together. */
int shadow_tap_count(float radiusTexels)
{
    return int(clamp(ceil(radiusTexels * radiusTexels * 0.8), 12.0, 40.0));
}
/* Beyond the tap budget, each bilinear comparison spans as many texels as the
 * taps are apart. This turns separate shifted shadow copies into one ramp. */
float shadow_lattice_step(float radiusTexels, int tapCount)
{
    return max(1.0, radiusTexels * sqrt(3.14159265 / float(tapCount)));
}
float shadow_linear_depth(float depth, int shadowKind,
                          float nearPlane, float farPlane)
{
    float safeNear = max(nearPlane, 0.0001);
    float safeFar = max(farPlane, safeNear + 0.0001);
    return safeNear + depth * (safeFar - safeNear);
}
/* Normalized depth of the receiver plane along the light ray through uv.
 * plane = receiver normal dotted with (relative, right, up, forward);
 * projection = (half span, projection centre);
 * range = (near, far, depth at the shaded pixel). */
float planar_receiver_depth(float2 uv, int shadowKind, float4 plane,
                            float4 projection, float3 range)
{
    float2 ndc = float2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
    float numerator = plane.x - dot(plane.yz, projection.zw);
    float denominator = plane.w;
    if (shadowKind == 1)
        denominator += dot(plane.yz, projection.xy * ndc);
    else
        numerator -= dot(plane.yz, projection.xy * ndc);
    if (abs(denominator) <= 0.0001)
        return range.z;
    float depth = numerator / denominator;
    if (depth <= 0.000001)
        return range.z;
    float normalized = (depth - range.x) / max(range.y - range.x, 0.0001);
    return clamp(normalized, range.z - 0.25, range.z + 0.25);
}
/* Bilinear blend of four depth comparisons: removes the texel staircase that a
 * single point comparison draws along every shadow edge. */
float planar_shadow_compare_level(int shadowIndex, float2 uv, float2 texelSize,
                            float latticeStep, float bias, int shadowKind,
                            float4 plane, float4 projection, float3 range)
{
    float2 cell = texelSize * latticeStep;
    float2 grid = uv / cell - 0.5;
    float2 base = floor(grid);
    float2 blend = grid - base;
    float4 occluded = float4(0.0, 0.0, 0.0, 0.0);
    [loop] for (int corner = 0; corner < 4; ++corner) {
        float2 offset = float2(float(corner - (corner / 2) * 2),
                               float(corner / 2));
        float2 cornerUv = (base + offset + 0.5) * cell;
        cornerUv = (floor(cornerUv / texelSize) + 0.5) * texelSize;
        float casterDepth = sample_planar_shadow_depth(shadowIndex, cornerUv);
        float receiverDepth = planar_receiver_depth(
            cornerUv, shadowKind, plane, projection, range);
        float result = step(casterDepth + bias, receiverDepth);
        if (corner == 0) occluded.x = result;
        else if (corner == 1) occluded.y = result;
        else if (corner == 2) occluded.z = result;
        else occluded.w = result;
    }
    return lerp(lerp(occluded.x, occluded.y, blend.x),
                lerp(occluded.z, occluded.w, blend.x), blend.y);
}
)"
R"(/* Blocker depth and weight under one search tap. The bilinear weights make the
 * estimate change continuously, so the penumbra width has no hard steps. */
float2 planar_blocker_sample(int shadowIndex, float2 uv, float2 texelSize,
                             float bias, int shadowKind, float4 plane,
                             float4 projection, float3 range)
{
    float2 grid = uv / texelSize - 0.5;
    float2 base = floor(grid);
    float2 blend = grid - base;
    float2 blockers = float2(0.0, 0.0);
    [loop] for (int corner = 0; corner < 4; ++corner) {
        float2 offset = float2(float(corner - (corner / 2) * 2),
                               float(corner / 2));
        float2 cornerUv = (base + offset + 0.5) * texelSize;
        float casterDepth = sample_planar_shadow_depth(shadowIndex, cornerUv);
        float receiverDepth = planar_receiver_depth(
            cornerUv, shadowKind, plane, projection, range);
        float2 weight = lerp(1.0 - blend, blend, offset);
        float blocked = step(casterDepth + bias, receiverDepth) *
            weight.x * weight.y;
        blockers += float2(shadow_linear_depth(
            casterDepth, shadowKind, range.x, range.y), 1.0) * blocked;
    }
    return blockers;
}
/* Fractional spacings blend two fixed power-of-two lattices. A lattice whose
 * size varied per pixel would shift its samples and draw contour bands. */
float planar_shadow_compare(int shadowIndex, float2 uv, float2 texelSize,
                            float latticeStep, float bias, int shadowKind,
                            float4 plane, float4 projection, float3 range)
{
    float level = log2(max(latticeStep, 1.0));
    float lowLevel = floor(level);
    float levelBlend = level - lowLevel;
    int levelCount = levelBlend > 0.001 ? 2 : 1;
    float result = 0.0;
    [loop] for (int levelIndex = 0; levelIndex < levelCount; ++levelIndex) {
        float value = planar_shadow_compare_level(shadowIndex, uv, texelSize,
            exp2(lowLevel + float(levelIndex)), bias, shadowKind, plane,
            projection, range);
        result = levelIndex == 0 ? value : lerp(result, value, levelBlend);
    }
    return result;
}
float planar_shadow_visibility(int shadowIndex, float3 worldPosition,
                               int shadowKind, float3 lightPosition,
                               float4 basisRightCenterX,
                               float4 basisUpCenterY,
                               float3 basisForward,
                               float nearPlane, float farPlane,
                               float2 projectionSpan, float darkness,
                               float bias, float softness, float sourceSize,
                               float2 texelSize, float3 surfaceNormal)
{
    float3 relative = worldPosition - lightPosition;
    float depth = dot(relative, basisForward);
    if (depth <= 0.000001)
        return 1.0;
    float2 localPoint = float2(dot(relative, basisRightCenterX.xyz),
                               dot(relative, basisUpCenterY.xyz));
    float2 projectionCenter = float2(basisRightCenterX.w,
                                     basisUpCenterY.w);
    float2 halfSpan = max(projectionSpan * 0.5,
                          float2(0.0001, 0.0001));
    float2 ndcXY = shadowKind == 1
        ? (localPoint - projectionCenter) / max(halfSpan * depth,
            float2(0.0001, 0.0001))
        : (localPoint - projectionCenter) / halfSpan;
    float2 uv = float2(ndcXY.x * 0.5 + 0.5,
                       1.0 - (ndcXY.y * 0.5 + 0.5));
    float receiverDepth = (depth - nearPlane) /
        max(farPlane - nearPlane, 0.0001);
    if (uv.x <= 0.0 || uv.y <= 0.0 || uv.x >= 1.0 || uv.y >= 1.0 ||
        receiverDepth <= 0.0 || receiverDepth >= 1.0)
        return 1.0;
    float receiverLinear = shadow_linear_depth(
        receiverDepth, shadowKind, nearPlane, farPlane);
    float3 receiverNormal = normalize(surfaceNormal);
    float4 plane = float4(dot(receiverNormal, relative),
                          dot(receiverNormal, basisRightCenterX.xyz),
                          dot(receiverNormal, basisUpCenterY.xyz),
                          dot(receiverNormal, basisForward));
    float4 projection = float4(halfSpan, projectionCenter);
    float3 range = float3(nearPlane, farPlane, receiverDepth);
    float sourceRadius = max(sourceSize, 0.0) * 0.5;
    float2 safeSpan = max(projectionSpan, float2(0.0001, 0.0001));
    float2 minimumRadius = texelSize * 1.5;
    /* Authored softness is a fraction of the map (texels of a 2048 map), so a
     * reduced-resolution preview keeps the same penumbra width. */
    float manualUv = max(softness, 0.0) * 2.0 / 2048.0;
    float2 manualRadius = float2(manualUv, manualUv);
    float2 physicalSearch = shadowKind == 1
        ? sourceRadius / max(safeSpan * receiverLinear,
              float2(0.0001, 0.0001))
        : sourceRadius / safeSpan;
    float2 physicalPenumbra = float2(0.0, 0.0);
    /* Fades the result in where the search barely touches a caster, so the
     * limit of the search never shows as an edge. */
    float searchCoverage = 1.0;
    if (max(physicalSearch.x / texelSize.x,
            physicalSearch.y / texelSize.y) > 1.0) {
        float2 searchRadius = clamp(
            physicalSearch + manualRadius + minimumRadius,
            minimumRadius, float2(0.16, 0.16));
        /* The centre tap keeps thin casters from slipping between taps. */
        float2 blockers = planar_blocker_sample(shadowIndex, uv, texelSize,
            bias, shadowKind, plane, projection, range);
        [loop] for (int sampleIndex = 0; sampleIndex < 16; ++sampleIndex) {
            /* Taps fade towards the rim of the search disk. */
            float tapWeight = 1.0 - (float(sampleIndex) + 0.5) / 16.0;
            blockers += planar_blocker_sample(shadowIndex,
                uv + shadow_disk_offset(sampleIndex, 16) * searchRadius,
                texelSize, bias, shadowKind, plane, projection, range) *
                tapWeight;
        }
        if (blockers.y <= 0.0001)
            return 1.0;
        float blockerLinear = blockers.x / blockers.y;
        searchCoverage = saturate(blockers.y * 4.0);
        float separation = max(receiverLinear - blockerLinear, 0.0);
        physicalPenumbra = shadowKind == 1
            ? sourceRadius / safeSpan * separation /
                max(receiverLinear * blockerLinear, 0.0001)
            : sourceRadius / safeSpan * separation /
                max(blockerLinear, 1.0);
    }
    float2 filterRadius = clamp(manualRadius + physicalPenumbra,
        minimumRadius, max(minimumRadius, float2(0.16, 0.16)));
    float radiusTexels = max(filterRadius.x / texelSize.x,
                             filterRadius.y / texelSize.y);
    int tapCount = shadow_tap_count(radiusTexels);
    float latticeStep = shadow_lattice_step(radiusTexels, tapCount);
    float occluded = 0.0;
    [loop] for (int tapIndex = 0; tapIndex < tapCount; ++tapIndex) {
        occluded += planar_shadow_compare(shadowIndex,
            uv + shadow_disk_offset(tapIndex, tapCount) * filterRadius,
            texelSize, latticeStep, bias, shadowKind, plane, projection,
            range);
    }
    return 1.0 - clamp(darkness, 0.0, 1.0) * searchCoverage *
        occluded / float(tapCount);
}
)"
R"(int point_shadow_face_index(float3 direction)
{
    float3 axis = abs(direction);
    if (axis.x >= axis.y && axis.x >= axis.z)
        return direction.x >= 0.0 ? 0 : 1;
    if (axis.y >= axis.z)
        return direction.y >= 0.0 ? 2 : 3;
    return direction.z >= 0.0 ? 4 : 5;
}
/* xy are face-local clip coordinates; z is signed distance along the face.
 * The writer uses the identical projection so the atlas never depends on a
 * second matrix convention in the receiver shader. */
float3 point_shadow_face_projection(int faceIndex, float3 direction)
{
    if (faceIndex == 0) return float3(-direction.z, -direction.y,  direction.x);
    if (faceIndex == 1) return float3( direction.z, -direction.y, -direction.x);
    if (faceIndex == 2) return float3( direction.x,  direction.z,  direction.y);
    if (faceIndex == 3) return float3( direction.x, -direction.z, -direction.y);
    if (faceIndex == 4) return float3( direction.x, -direction.y,  direction.z);
    return float3(-direction.x, -direction.y, -direction.z);
}
float2 point_shadow_face_local_uv(int faceIndex, float3 direction,
                                  float2 faceTexelSize)
{
    float3 faceProjection = point_shadow_face_projection(
        faceIndex, direction);
    float2 facePosition = faceProjection.xy /
        max(faceProjection.z, 0.000001);
    float2 localUv = float2(facePosition.x * 0.5 + 0.5,
                            1.0 - (facePosition.y * 0.5 + 0.5));
    return clamp(localUv, faceTexelSize * 0.5,
                  1.0 - faceTexelSize * 0.5);
}
float3 point_shadow_face_direction(int faceIndex, float2 localUv)
{
    float2 facePosition = float2(localUv.x * 2.0 - 1.0,
                                 1.0 - localUv.y * 2.0);
    if (faceIndex == 0)
        return normalize(float3(1.0, -facePosition.y, -facePosition.x));
    if (faceIndex == 1)
        return normalize(float3(-1.0, -facePosition.y, facePosition.x));
    if (faceIndex == 2)
        return normalize(float3(facePosition.x, 1.0, facePosition.y));
    if (faceIndex == 3)
        return normalize(float3(facePosition.x, -1.0, -facePosition.y));
    if (faceIndex == 4)
        return normalize(float3(facePosition.x, -facePosition.y, 1.0));
    return normalize(float3(-facePosition.x, -facePosition.y, -1.0));
}
float2 point_shadow_atlas_uv(float3 direction, float2 atlasTexelSize)
{
    int faceIndex = point_shadow_face_index(direction);
    float2 tile = faceIndex <= 2
        ? float2(float(faceIndex), 0.0)
        : float2(float(faceIndex - 3), 1.0);
    float2 faceTexelSize = atlasTexelSize * float2(3.0, 2.0);
    float2 localUv = point_shadow_face_local_uv(
        faceIndex, direction, faceTexelSize);
    return (tile + localUv) / float2(3.0, 2.0);
}
float point_shadow_receiver_depth_for_ray(
    float3 sampleDirection, float receiverDistance, float3 receiverNormal,
    float receiverPlaneNumerator, float farPlane)
{
    float sampleReceiverDistance = receiverDistance;
    float receiverPlaneDenominator = dot(sampleDirection, receiverNormal);
    if (abs(receiverPlaneDenominator) > 0.000001) {
        float planeDistance = receiverPlaneNumerator /
            receiverPlaneDenominator;
        if (planeDistance > 0.0)
            sampleReceiverDistance = planeDistance;
    }
    float sampleReceiverDepth = sampleReceiverDistance / farPlane;
    return sampleReceiverDepth;
}
float2 point_shadow_point_sample_depths(
    int shadowIndex, int faceIndex, float2 texelCenter,
    float receiverDistance, float3 receiverNormal,
    float receiverPlaneNumerator, float farPlane)
{
    float2 tile = faceIndex <= 2
        ? float2(float(faceIndex), 0.0)
        : float2(float(faceIndex - 3), 1.0);
    float casterDepth = sample_shadow_depth(
        shadowIndex, (tile + texelCenter) / float2(3.0, 2.0));
    float3 texelDirection = point_shadow_face_direction(
        faceIndex, texelCenter);
    float receiverDepth = point_shadow_receiver_depth_for_ray(
        texelDirection, receiverDistance, receiverNormal,
        receiverPlaneNumerator, farPlane);
    return float2(casterDepth, receiverDepth);
}
/* Bilinear blend of four depth comparisons inside one cube face. */
float point_shadow_compare_level(
    int shadowIndex, float3 sampleDirection, float receiverDistance,
    float3 receiverNormal, float receiverPlaneNumerator, float farPlane,
    float2 atlasTexelSize, float latticeStep, float bias)
{
    int faceIndex = point_shadow_face_index(sampleDirection);
    float2 faceTexelSize = atlasTexelSize * float2(3.0, 2.0);
    float2 localUv = point_shadow_face_local_uv(
        faceIndex, sampleDirection, faceTexelSize);
    float2 halfTexel = faceTexelSize * 0.5;
    float2 cell = faceTexelSize * latticeStep;
    float2 grid = localUv / cell - 0.5;
    float2 base = floor(grid);
    float2 blend = grid - base;
    float4 occluded = float4(0.0, 0.0, 0.0, 0.0);
    [loop] for (int corner = 0; corner < 4; ++corner) {
        float2 offset = float2(float(corner - (corner / 2) * 2),
                               float(corner / 2));
        float2 cornerUv = (base + offset + 0.5) * cell;
        float2 texelCenter = clamp(
            (floor(cornerUv / faceTexelSize) + 0.5) * faceTexelSize,
            halfTexel, 1.0 - halfTexel);
        float2 sampleDepths = point_shadow_point_sample_depths(
            shadowIndex, faceIndex, texelCenter, receiverDistance,
            receiverNormal, receiverPlaneNumerator, farPlane);
        float result = step(sampleDepths.x + bias, sampleDepths.y);
        if (corner == 0) occluded.x = result;
        else if (corner == 1) occluded.y = result;
        else if (corner == 2) occluded.z = result;
        else occluded.w = result;
    }
    return lerp(lerp(occluded.x, occluded.y, blend.x),
                lerp(occluded.z, occluded.w, blend.x), blend.y);
}
float point_shadow_compare(
    int shadowIndex, float3 sampleDirection, float receiverDistance,
    float3 receiverNormal, float receiverPlaneNumerator, float farPlane,
    float2 atlasTexelSize, float latticeStep, float bias)
{
    float level = log2(max(latticeStep, 1.0));
    float lowLevel = floor(level);
    float levelBlend = level - lowLevel;
    int levelCount = levelBlend > 0.001 ? 2 : 1;
    float result = 0.0;
    [loop] for (int levelIndex = 0; levelIndex < levelCount; ++levelIndex) {
        float value = point_shadow_compare_level(
            shadowIndex, sampleDirection, receiverDistance, receiverNormal,
            receiverPlaneNumerator, farPlane, atlasTexelSize,
            exp2(lowLevel + float(levelIndex)), bias);
        result = levelIndex == 0 ? value : lerp(result, value, levelBlend);
    }
    return result;
}
/* Continuous blocker estimate for one search tap inside one cube face. */
float2 point_blocker_sample(
    int shadowIndex, float3 sampleDirection, float receiverDistance,
    float3 receiverNormal, float receiverPlaneNumerator, float farPlane,
    float2 atlasTexelSize, float bias)
{
    int faceIndex = point_shadow_face_index(sampleDirection);
    float2 faceTexelSize = atlasTexelSize * float2(3.0, 2.0);
    float2 localUv = point_shadow_face_local_uv(
        faceIndex, sampleDirection, faceTexelSize);
    float2 halfTexel = faceTexelSize * 0.5;
    float2 grid = localUv / faceTexelSize - 0.5;
    float2 base = floor(grid);
    float2 blend = grid - base;
    float2 blockers = float2(0.0, 0.0);
    [loop] for (int corner = 0; corner < 4; ++corner) {
        float2 offset = float2(float(corner - (corner / 2) * 2),
                               float(corner / 2));
        float2 texelCenter = clamp((base + offset + 0.5) * faceTexelSize,
            halfTexel, 1.0 - halfTexel);
        float2 sampleDepths = point_shadow_point_sample_depths(
            shadowIndex, faceIndex, texelCenter, receiverDistance,
            receiverNormal, receiverPlaneNumerator, farPlane);
        float2 weight = lerp(1.0 - blend, blend, offset);
        float blocked = step(sampleDepths.x + bias, sampleDepths.y) *
            weight.x * weight.y;
        blockers += float2(sampleDepths.x * farPlane, 1.0) * blocked;
    }
    return blockers;
}
float point_shadow_visibility(int shadowIndex, float3 worldPosition,
                              float3 lightPosition, float nearPlane,
                              float farPlane, float darkness, float bias,
                              float softness, float sourceSize,
                              float2 atlasTexelSize, float3 surfaceNormal)
{
    float3 fromLight = worldPosition - lightPosition;
    float receiverDistance = length(fromLight);
    if (receiverDistance <= 0.000001 || farPlane <= 0.000001)
        return 1.0;
    float receiverDepth = receiverDistance / farPlane;
    if (receiverDepth <= 0.0 || receiverDepth >= 1.0)
        return 1.0;
    float3 direction = fromLight / receiverDistance;
    float3 receiverNormal = normalize(surfaceNormal);
    float receiverPlaneNumerator = dot(fromLight, receiverNormal);
    float3 tangentSeed = abs(direction.y) < 0.999
        ? float3(0.0, 1.0, 0.0) : float3(1.0, 0.0, 0.0);
    float3 tangent = normalize(cross(tangentSeed, direction));
    float3 bitangent = normalize(cross(direction, tangent));
    /* A face spans two units at unit distance, so this is one texel's angle. */
    float texelAngle = 2.0 * max(atlasTexelSize.x * 3.0,
                                 atlasTexelSize.y * 2.0);
    float sourceRadius = max(sourceSize, 0.0) * 0.5;
    /* Authored softness is measured on a 1024 px face, independent of the
     * resolution actually used. */
    float manualAngular = max(softness, 0.0) * 2.0 / 1024.0;
    float minimumAngular = texelAngle * 1.5;
    float physicalSearchAngular = sourceRadius /
        max(receiverDistance, 0.0001);
    float physicalPenumbraAngular = 0.0;
    float searchCoverage = 1.0;
    if (physicalSearchAngular > texelAngle) {
        float searchAngular = clamp(
            physicalSearchAngular + manualAngular + minimumAngular,
            minimumAngular, max(minimumAngular, 0.18));
        float2 blockers = point_blocker_sample(
            shadowIndex, direction, receiverDistance, receiverNormal,
            receiverPlaneNumerator, farPlane, atlasTexelSize, bias);
        [loop] for (int sampleIndex = 0; sampleIndex < 16; ++sampleIndex) {
            float2 disk = shadow_disk_offset(sampleIndex, 16);
            float3 sampleDirection = normalize(direction +
                (tangent * disk.x + bitangent * disk.y) * searchAngular);
            float tapWeight = 1.0 - (float(sampleIndex) + 0.5) / 16.0;
            blockers += point_blocker_sample(
                shadowIndex, sampleDirection, receiverDistance,
                receiverNormal, receiverPlaneNumerator, farPlane,
                atlasTexelSize, bias) * tapWeight;
        }
        /* Most visible pixels have no blocker and stop after the search. */
        if (blockers.y <= 0.0001)
            return 1.0;
        float blockerDistance = blockers.x / blockers.y;
        searchCoverage = saturate(blockers.y * 4.0);
        physicalPenumbraAngular = sourceRadius *
            max(receiverDistance - blockerDistance, 0.0) /
            max(blockerDistance * receiverDistance, 0.0001);
    }
    float filterAngular = clamp(manualAngular + physicalPenumbraAngular,
        minimumAngular, max(minimumAngular, 0.18));
    float radiusTexels = filterAngular / texelAngle;
    int tapCount = shadow_tap_count(radiusTexels);
    float latticeStep = shadow_lattice_step(radiusTexels, tapCount);
    float occluded = 0.0;
    [loop] for (int tapIndex = 0; tapIndex < tapCount; ++tapIndex) {
        float2 disk = shadow_disk_offset(tapIndex, tapCount);
        float3 sampleDirection = normalize(direction +
            (tangent * disk.x + bitangent * disk.y) * filterAngular);
        occluded += point_shadow_compare(
            shadowIndex, sampleDirection, receiverDistance, receiverNormal,
            receiverPlaneNumerator, farPlane, atlasTexelSize, latticeStep,
            bias);
    }
    return 1.0 - clamp(darkness, 0.0, 1.0) * searchCoverage *
        occluded / float(tapCount);
}
)"
R"(float shadow_visibility(int shadowIndex, float3 worldPosition,
                        float4x4 shadowMatrix, int enabled, int shadowKind,
                        float3 shadowLightPosition,
                        float4 shadowBasisRightCenterX,
                        float4 shadowBasisUpCenterY,
                        float3 shadowBasisForward, float shadowNear,
                        float shadowFar, float2 shadowProjectionSpan,
                        float darkness, float bias, float softness,
                        float sourceSize, float2 texelSize,
                        float3 surfaceNormal)
{
    if (enabled == 0)
        return 1.0;
    if (shadowKind == 2)
        return point_shadow_visibility(
            shadowIndex, worldPosition, shadowLightPosition, shadowNear,
            shadowFar, darkness, bias, softness, sourceSize, texelSize,
            surfaceNormal);
    if (shadowKind == 1 || shadowKind == 3)
        return planar_shadow_visibility(
            shadowIndex, worldPosition, shadowKind, shadowLightPosition,
            shadowBasisRightCenterX, shadowBasisUpCenterY,
            shadowBasisForward, shadowNear, shadowFar,
            shadowProjectionSpan, darkness, bias, softness, sourceSize,
            texelSize, surfaceNormal);
    return 1.0;
}
)"
R"(
/* One inlined copy of the shadow kernels serves all four light slots. */
float light_slot_shadow_visibility(int lightSlot, float3 worldPosition,
                                   float3 surfaceNormal)
{
    float4x4 slotShadowViewProj = shadowViewProj0;
    int slotShadowEnabled = shadowEnabled0;
    int slotShadowKind = shadowKind0;
    float3 slotShadowLightPosition = shadowLightPosition0;
    float4 slotShadowBasisRightCenterX = shadowBasisRightCenterX0;
    float4 slotShadowBasisUpCenterY = shadowBasisUpCenterY0;
    float3 slotShadowBasisForward = shadowBasisForward0;
    float slotShadowNear = shadowNear0;
    float slotShadowFar = shadowFar0;
    float2 slotShadowProjectionSpan = shadowProjectionSpan0;
    float slotShadowDarkness = shadowDarkness0;
    float slotShadowBias = shadowBias0;
    float slotShadowSoftness = shadowSoftness0;
    float slotLightSourceSize = lightSourceSize0;
    float2 slotShadowTexelSize = shadowTexelSize0;
    if (lightSlot == 1) {
        slotShadowViewProj = shadowViewProj1;
        slotShadowEnabled = shadowEnabled1;
        slotShadowKind = shadowKind1;
        slotShadowLightPosition = shadowLightPosition1;
        slotShadowBasisRightCenterX = shadowBasisRightCenterX1;
        slotShadowBasisUpCenterY = shadowBasisUpCenterY1;
        slotShadowBasisForward = shadowBasisForward1;
        slotShadowNear = shadowNear1;
        slotShadowFar = shadowFar1;
        slotShadowProjectionSpan = shadowProjectionSpan1;
        slotShadowDarkness = shadowDarkness1;
        slotShadowBias = shadowBias1;
        slotShadowSoftness = shadowSoftness1;
        slotLightSourceSize = lightSourceSize1;
        slotShadowTexelSize = shadowTexelSize1;
    }
    else if (lightSlot == 2) {
        slotShadowViewProj = shadowViewProj2;
        slotShadowEnabled = shadowEnabled2;
        slotShadowKind = shadowKind2;
        slotShadowLightPosition = shadowLightPosition2;
        slotShadowBasisRightCenterX = shadowBasisRightCenterX2;
        slotShadowBasisUpCenterY = shadowBasisUpCenterY2;
        slotShadowBasisForward = shadowBasisForward2;
        slotShadowNear = shadowNear2;
        slotShadowFar = shadowFar2;
        slotShadowProjectionSpan = shadowProjectionSpan2;
        slotShadowDarkness = shadowDarkness2;
        slotShadowBias = shadowBias2;
        slotShadowSoftness = shadowSoftness2;
        slotLightSourceSize = lightSourceSize2;
        slotShadowTexelSize = shadowTexelSize2;
    }
    else if (lightSlot == 3) {
        slotShadowViewProj = shadowViewProj3;
        slotShadowEnabled = shadowEnabled3;
        slotShadowKind = shadowKind3;
        slotShadowLightPosition = shadowLightPosition3;
        slotShadowBasisRightCenterX = shadowBasisRightCenterX3;
        slotShadowBasisUpCenterY = shadowBasisUpCenterY3;
        slotShadowBasisForward = shadowBasisForward3;
        slotShadowNear = shadowNear3;
        slotShadowFar = shadowFar3;
        slotShadowProjectionSpan = shadowProjectionSpan3;
        slotShadowDarkness = shadowDarkness3;
        slotShadowBias = shadowBias3;
        slotShadowSoftness = shadowSoftness3;
        slotLightSourceSize = lightSourceSize3;
        slotShadowTexelSize = shadowTexelSize3;
    }
    return shadow_visibility(lightSlot, worldPosition,
        slotShadowViewProj,
        slotShadowEnabled,
        slotShadowKind,
        slotShadowLightPosition,
        slotShadowBasisRightCenterX,
        slotShadowBasisUpCenterY,
        slotShadowBasisForward,
        slotShadowNear,
        slotShadowFar,
        slotShadowProjectionSpan,
        slotShadowDarkness,
        slotShadowBias,
        slotShadowSoftness,
        slotLightSourceSize,
        slotShadowTexelSize,
        surfaceNormal);
}
/* Mip level of the material atlas for a surface with these map coordinates.
 * Derivatives must be taken outside flow control. */
float material_lod(float2 mapUv)
{
    float2 dx = ddx(mapUv) * materialAtlasInfo.x;
    float2 dy = ddy(mapUv) * materialAtlasInfo.x;
    return 0.5 * log2(max(max(dot(dx, dx), dot(dy, dy)), 0.00000001));
}
/* Maps cover the layer box once and repeat outside it. */
float4 sample_material_tile(int tile, float2 mapUv, float lod)
{
    float level = clamp(lod, 0.0, materialAtlasInfo.y);
    float edge = 0.5 * exp2(ceil(level)) / max(materialAtlasInfo.x, 1.0);
    float2 wrapped = mapUv - floor(mapUv);
    if (mapUv.x >= -0.001 && mapUv.x <= 1.001) wrapped.x = mapUv.x;
    if (mapUv.y >= -0.001 && mapUv.y <= 1.001) wrapped.y = mapUv.y;
    wrapped = clamp(wrapped, edge, max(edge, 1.0 - edge));
    float row = floor(float(tile) * 0.25);
    float2 cell = float2(float(tile) - row * 4.0, row);
    return materialAtlas.SampleLevel(textureSampler,
        (cell + wrapped) * float2(0.25, 0.5), level);
}
float3 sample_irradiance(float3 direction)
{
    float2 uv = environment_uv(direction);
    if (materialAtlasInfo.z < 0.5)
        return materialAtlas.SampleLevel(environmentSampler, uv, 0.0).rgb;
    float4 stored = sample_material_tile(4, uv, 0.0);
    return stored.rgb * stored.a * 16.0;
}
/* shadowPosition and shadowNormal describe the receiver used for shadow
 * lookups; they differ from the shaded point only on extrusion walls.
 * tangentU and tangentV point along increasing map u and v. */
float4 light_surface(float4 premultipliedColor, float3 worldPosition,
                     float3 surfaceNormal, float3 shadowPosition,
                     float3 shadowNormal, float2 mapUv, float mapLod,
                     float3 tangentU, float3 tangentV)
{
    if (premultipliedColor.a <= 0.000001)
        return premultipliedColor;
    if (lightingEnabled == 0) {
        if (materialPrimary.y > 0.5 && materialMapFlags.x > 0.5)
            return float4(premultipliedColor.rgb *
                sample_material_tile(0, mapUv, mapLod).rgb,
                premultipliedColor.a);
        return premultipliedColor;
    }
    float alpha = clamp(premultipliedColor.a, 0.0, 1.0);
    float3 baseColor = max(premultipliedColor.rgb / max(alpha, 0.000001),
                           float3(0.0, 0.0, 0.0));
    float3 normal = normalize(surfaceNormal);
    float3 viewDirection = normalize(cameraWorldPosition - worldPosition);
    /* Double-sided planar artwork should remain illuminable from the visible
     * side after negative scale or a camera crossing. */
    if (dot(normal, viewDirection) < 0.0)
        normal = -normal;

    float specularLevel = saturate(materialPrimary.x);
    float metallic = clamp(materialPbr.x, 0.0, 1.0);
    float roughness = clamp(materialPbr.y, 0.02, 1.0);
    float emissiveAmount = max(materialPbr.w, 0.0);
    float3 specularTint = float3(1.0, 1.0, 1.0);
    if (materialMapFlags.x > 0.5)
        baseColor *= sample_material_tile(0, mapUv, mapLod).rgb;
    if (materialMapFlags.y > 0.5)
        specularTint = sample_material_tile(1, mapUv, mapLod).rgb;
    if (materialMapFlags.z > 0.5 || materialMapFlags.w > 0.5) {
        float3 surface = sample_material_tile(3, mapUv, mapLod).rgb;
        if (materialMapFlags.z > 0.5)
            roughness = clamp(roughness * surface.g, 0.02, 1.0);
        if (materialMapFlags.w > 0.5)
            metallic *= surface.b;
    }
    if (materialMapFlags2.x > 0.5) {
        float3 bump = sample_material_tile(2, mapUv, mapLod).xyz * 2.0 - 1.0;
        bump.xy *= materialMapFlags2.z;
        float3 axisU = tangentU - normal * dot(tangentU, normal);
        if (dot(axisU, axisU) > 0.000000000001) {
            axisU = normalize(axisU);
            float3 axisV = tangentV - normal * dot(tangentV, normal);
            axisV -= axisU * dot(axisV, axisU);
            if (dot(axisV, axisV) > 0.000000000001) {
                axisV = normalize(axisV);
                /* +Y of the map is up, against increasing v. */
                normal = normalize(axisU * bump.x - axisV * bump.y +
                                   normal * max(bump.z, 0.05));
            }
        }
    }
    /* materialPrimary.z: head-on reflectance of the IOR, relative to 1.5. */
    float3 f0 = lerp(0.08 * specularLevel * materialPrimary.z * specularTint,
                     baseColor, metallic);
    float3 diffuseLight = float3(0.0, 0.0, 0.0);
    float3 specularLight = float3(0.0, 0.0, 0.0);
    float3 ambientLight = float3(0.0, 0.0, 0.0);

    float4 shadowVisibility = float4(1.0, 1.0, 1.0, 1.0);
    /*FXM_SHADOWS_BEGIN*/
    [loop] for (int lightSlot = 0; lightSlot < 4; ++lightSlot) {
        float visibility = light_slot_shadow_visibility(
            lightSlot, shadowPosition, shadowNormal);
        if (lightSlot == 0) shadowVisibility.x = visibility;
        else if (lightSlot == 1) shadowVisibility.y = visibility;
        else if (lightSlot == 2) shadowVisibility.z = visibility;
        else shadowVisibility.w = visibility;
    }
    /*FXM_SHADOWS_END*/
    /*FXM_IES_BEGIN*/
    shadowVisibility *= float4(
        ies_share(0, iesAcross0, iesSpan0, lightPositionType0.xyz,
                  lightDirectionIntensity0.xyz, worldPosition),
        ies_share(1, iesAcross1, iesSpan1, lightPositionType1.xyz,
                  lightDirectionIntensity1.xyz, worldPosition),
        ies_share(2, iesAcross2, iesSpan2, lightPositionType2.xyz,
                  lightDirectionIntensity2.xyz, worldPosition),
        ies_share(3, iesAcross3, iesSpan3, lightPositionType3.xyz,
                  lightDirectionIntensity3.xyz, worldPosition));
    /*FXM_IES_END*/

    accumulate_light(lightPositionType0, lightDirectionIntensity0,
        lightColorEnabled0, lightParams0, lightSourceSize0, lightFalloff0,
        shadowVisibility.x, worldPosition, normal,
        viewDirection, roughness, f0,
        diffuseLight, specularLight, ambientLight);
    accumulate_light(lightPositionType1, lightDirectionIntensity1,
        lightColorEnabled1, lightParams1, lightSourceSize1, lightFalloff1,
        shadowVisibility.y, worldPosition, normal,
        viewDirection, roughness, f0,
        diffuseLight, specularLight, ambientLight);
    accumulate_light(lightPositionType2, lightDirectionIntensity2,
        lightColorEnabled2, lightParams2, lightSourceSize2, lightFalloff2,
        shadowVisibility.z, worldPosition, normal,
        viewDirection, roughness, f0,
        diffuseLight, specularLight, ambientLight);
    accumulate_light(lightPositionType3, lightDirectionIntensity3,
        lightColorEnabled3, lightParams3, lightSourceSize3, lightFalloff3,
        shadowVisibility.w, worldPosition, normal,
        viewDirection, roughness, f0,
        diffuseLight, specularLight, ambientLight);

    /* Ambient lights and an environment without a map surround the surface
     * evenly. A map provides irradiance for the diffuse part and a mip chosen
     * by roughness for the reflection. */
    float3 environmentSpecular = environment_brdf(
        f0, roughness, saturate(dot(normal, viewDirection)));
    float3 diffuseColor = baseColor * (1.0 - metallic);
    float3 diffuseResponse = diffuseColor * (1.0 - environmentSpecular);
    float3 environmentContribution = (environmentUniform + ambientLight) *
        (diffuseResponse + environmentSpecular);
    if (environmentMapEnabled != 0) {
        float3 irradiance = sample_irradiance(normal) * environmentMapTint;
        float3 reflected = reflect(-viewDirection, normal);
        float3 glossy = environmentRadiance.SampleLevel(
            environmentSampler, environment_uv(reflected),
            roughness * environmentMapParams.y).rgb * environmentMapTint;
        environmentContribution += irradiance * diffuseResponse +
            glossy * environmentSpecular;
    }
    float3 emission = materialEmissive.rgb *
        (emissiveAmount * materialEmissive.a);
    if (materialMapFlags2.y > 0.5)
        emission *= sample_material_tile(5, mapUv, mapLod).rgb;
    if (materialMapFlags2.w > 0.5)
        emission *= sample_material_tile(3, mapUv, mapLod).r;
    float3 litColor = diffuseColor * diffuseLight + specularLight +
        environmentContribution + emission;
    return float4(max(litColor, float3(0.0, 0.0, 0.0)) * alpha, alpha);
}
float4 apply_material_lighting(float4 premultipliedColor, float2 uv)
{
    float3 facePosition = planeOrigin + planeAxisU * uv.x + planeAxisV * uv.y;
    float2 mapUv = materialMapTransform.xy + uv * materialMapTransform.zw;
    return light_surface(premultipliedColor, facePosition, worldNormal,
        facePosition, worldNormal, mapUv, material_lod(mapUv), planeAxisU,
        planeAxisV);
}
float4 surface_color(VertDataOut v)
{
    float clipAlpha = 1.0;
    if (imageClipEnabled != 0) {
        float2 logicalPoint = v.uv * imageLogicalSize;
        clipAlpha = rounded_box_alpha(logicalPoint, imageClipRect, imageCornerRadii);
    }
    return sample_scaled_image(v.uv) *
        (weight * transition_alpha(v.uv) * clipAlpha * projected_mask_alpha(v));
}
float4 layer_color(VertDataOut v)
{
    return apply_material_lighting(surface_color(v), v.uv);
}
float4 view_depth(float4 clipPos)
{
    float distanceValue = depthOutput.y > 0.5
        ? lerp(depthOutput.z, depthOutput.w, saturate(clipPos.z / clipPos.w))
        : abs(clipPos.w);
    return float4(distanceValue, 0.0, 0.0, depthOutput.x > 1.5 ? 0.0 : 1.0);
}
/* Plane behind which the mirrored pass draws nothing; zero otherwise. */
uniform float4 mirrorClip;
/* View depth, octahedral world normal and, packed in alpha, the reflection
 * strength (whole part, 0-255) and roughness (fraction); negative on the
 * planar mirror. */
float4 reflection_surface(float4 clipPos, float3 worldPosition,
                          float3 surfaceNormal, float4 color)
{
    float4 result = view_depth(clipPos);
    if (depthOutput.x < 1.5 || lightingEnabled == 0)
        return result;
    float3 normal = normalize(surfaceNormal);
    float3 viewDirection = normalize(cameraWorldPosition - worldPosition);
    if (dot(normal, viewDirection) < 0.0)
        normal = -normal;
    float metallic = saturate(materialPbr.x);
    float roughness = saturate(materialPbr.y);
    float3 f0 = lerp(float3(0.08, 0.08, 0.08) * saturate(materialPrimary.x) *
        materialPrimary.z,
        saturate(color.rgb / max(color.a, 0.000001)), metallic);
    /* Rough surfaces keep only their environment reflection. */
    float strength = saturate(dot(environment_brdf(f0, roughness,
        saturate(dot(normal, viewDirection))),
        float3(0.2126, 0.7152, 0.0722)) * saturate((0.85 - roughness) * 4.0));
    float packedValue = floor(strength * 255.0 + 0.5) +
        saturate(materialPbr.y) * 0.9;
    if (packedValue < 1.0)
        return result;
    float3 n = normal / (abs(normal.x) + abs(normal.y) + abs(normal.z));
    float2 encoded = n.xy;
    if (n.z < 0.0)
        encoded = (1.0 - abs(n.yx)) *
            float2(n.x >= 0.0 ? 1.0 : -1.0, n.y >= 0.0 ? 1.0 : -1.0);
    result.gb = encoded;
    result.a = depthOutput.x > 2.5 ? -packedValue : packedValue;
    return result;
}
float4 PSLayer(VertDataOut v) : TARGET
{
    return layer_color(v);
}
float4 PSDepthLayer(VertDataOut v) : TARGET
{
    float3 facePosition = planeOrigin + planeAxisU * v.uv.x +
        planeAxisV * v.uv.y;
    if (depthOutput.x > 0.5) {
        float4 surface = surface_color(v);
        if ((surface.a - 0.5) < 0.0) discard;
        return reflection_surface(v.clipPos, facePosition, worldNormal,
                                  surface);
    }
    if ((dot(mirrorClip.xyz, facePosition) + mirrorClip.w) < 0.0) discard;
    float4 color = layer_color(v);
    if (color.a < 0.0039215686)
        discard;
    return color;
}
technique Draw { pass { vertex_shader = VSDefault(v); pixel_shader = PSLayer(v); } }
technique DepthDraw { pass { vertex_shader = VSDefault(v); pixel_shader = PSDepthLayer(v); } }
)";

/* The lit copy ships as two effects. A layer without a ready shadow map uses
 * the variant without shadow kernels, which D3DCompiler builds in well under a
 * second. The [loop] attributes stop fxc from unrolling every shadow tap, which
 * took minutes while the graphics lock was held. They are HLSL-only. */
/* The loop attributes are HLSL-only: the OpenGL shader converter of libobs
 * takes them as a syntax error. */
static void strip_hlsl_attributes(std::string &source)
{
    const std::string attribute = "[loop] ";
    for (std::size_t at = source.find(attribute); at != std::string::npos;
         at = source.find(attribute, at))
        source.erase(at, attribute.size());
}

/* The source of an effect for the device in use. Requires an active graphics
 * context. */
static std::string gpu_effect_source_for_device(const char *effect)
{
    std::string source = effect;
    if (gs_get_device_type() != GS_DEVICE_DIRECT3D_11)
        strip_hlsl_attributes(source);
    return source;
}

static std::string build_gpu_lit_layer_copy_effect_source(bool with_shadows)
{
    std::string source = kGpuLitLayerCopyEffect;
    if (!with_shadows) {
        const std::string begin_marker = "/*FXM_SHADOWS_BEGIN*/";
        const std::string end_marker = "/*FXM_SHADOWS_END*/";
        const std::size_t begin = source.find(begin_marker);
        const std::size_t end = source.find(end_marker);
        if (begin != std::string::npos && end != std::string::npos &&
            end > begin)
            source.erase(begin, end + end_marker.size() - begin);
    }
    if (gs_get_device_type() != GS_DEVICE_DIRECT3D_11) {
        strip_hlsl_attributes(source);
        /* libobs takes no uniform arrays on OpenGL: there a light with an IES
         * profile shines without it. */
        const std::string ies_begin = "/*FXM_IES_BEGIN*/";
        const std::string ies_end = "/*FXM_IES_END*/";
        for (std::size_t at = source.find(ies_begin); at != std::string::npos;
             at = source.find(ies_begin, at)) {
            const std::size_t end = source.find(ies_end, at);
            if (end == std::string::npos)
                break;
            source.erase(at, end + ies_end.size() - at);
        }
    }
    return source;
}

/* Side walls of extruded layers. Appended to a lit effect so they share its
 * materials, lights, shadows and transitions. Each wall continues the colour
 * found just inside the face outline. */
static constexpr const char *kGpuExtrusionMeshSnippet = R"(
/* Explicit basis vectors avoid backend-specific matrix packing. */
uniform float3 meshOrigin;
uniform float3 meshAxisX;
uniform float3 meshAxisY;
uniform float3 meshAxisZ;
uniform float3 meshNormalX;
uniform float3 meshNormalY;
uniform float3 meshNormalZ;
uniform float2 materialBoxSize;
/* Size of the face raster in layer units. */
uniform float2 meshRasterSize;
/* 1 for extrusion walls, 0 for 3D Object meshes whose UVs are authored. */
uniform float meshUnfold;
/* Size and place of a 3D Object's unit mesh in the layer. */
uniform float3 meshScale;
uniform float3 meshOffset;
uniform float4 meshUvTransform;
/* A model's own material colour (rgb) and alpha. With meshTintReplace set the
 * fill raster gives only coverage and the colour comes from the material. */
uniform float4 meshTint = {1.0, 1.0, 1.0, 1.0};
uniform float meshTintReplace = 0.0;
/* Occlusion baked into the geometry: one tile of aoAtlas per triangle. */
uniform texture2d aoAtlas;
uniform float aoAmount = 0.0;
sampler_state aoSampler { Filter = Linear; AddressU = Clamp; AddressV = Clamp; };
struct MeshDataIn { float4 pos : POSITION; float3 normal : NORMAL; float2 uv : TEXCOORD0; float2 aoUv : TEXCOORD1; };
struct MeshDataOut { float4 pos : POSITION; float2 uv : TEXCOORD0; float4 clipPos : TEXCOORD1; float3 worldPosition : TEXCOORD2; float3 surfaceNormal : TEXCOORD3; float2 mapUv : TEXCOORD4; float2 inwardUv : TEXCOORD5; float2 aoUv : TEXCOORD6; };
MeshDataOut VSMesh(MeshDataIn v)
{
    MeshDataOut o;
    float3 position = meshOffset + v.pos.xyz * meshScale;
    /* Normals follow the inverse of the stretch. */
    float3 normal = normalize(v.normal / meshScale);
    float2 uv = meshUvTransform.xy + v.uv * meshUvTransform.zw;
    o.pos = mul(float4(position, 1.0), ViewProj);
    o.clipPos = o.pos;
    o.uv = uv;
    o.aoUv = v.aoUv;
    o.worldPosition = meshOrigin + meshAxisX * position.x +
        meshAxisY * position.y + meshAxisZ * position.z;
    o.surfaceNormal = meshNormalX * normal.x + meshNormalY * normal.y +
        meshNormalZ * normal.z;
    /* Walls unfold the maps outwards from the face, so they do not smear
     * along the extrusion axis. */
    float2 outward = normal.xy / max(length(normal.xy), 0.000001);
    o.mapUv = materialMapTransform.xy + uv * materialMapTransform.zw +
        outward * (meshUnfold * position.z * saturate(1.0 - abs(normal.z) * 2.0)) /
        max(materialBoxSize, float2(0.0001, 0.0001));
    /* Raster step of one layer unit from the outline into the face. */
    o.inwardUv = length(normal.xy) > 0.001 && meshUnfold > 0.5
        ? -outward / max(meshRasterSize, float2(0.0001, 0.0001))
        : float2(0.0, 0.0);
    return o;
}
/* A mesh UV outside the fill raster repeats, as the material maps do.
 * Clamping it would read the raster's transparent border as coverage. */
float2 mesh_repeat_uv(float2 uv)
{
    float2 size = max(abs(meshUvTransform.zw), float2(0.000001, 0.000001));
    float2 raw = (uv - meshUvTransform.xy) / size;
    if (raw.x < -0.001 || raw.x > 1.001)
        raw.x = frac(raw.x);
    if (raw.y < -0.001 || raw.y > 1.001)
        raw.y = frac(raw.y);
    return meshUvTransform.xy + raw * size;
}
float4 PSMeshShaded(MeshDataOut v) : TARGET
{
    VertDataOut flatIn;
    flatIn.pos = v.pos;
    flatIn.uv = v.uv;
    flatIn.clipPos = v.clipPos;
    float mapLod = material_lod(v.mapUv);
    float3 worldDx = ddx(v.worldPosition);
    float3 worldDy = ddy(v.worldPosition);
    float2 mapDx = ddx(v.mapUv);
    float2 mapDy = ddy(v.mapUv);
    /* The colour is picked up next to the outline, where antialiasing or a
     * soft stroke can leave the face partly transparent. A solid must not
     * inherit that, so the most opaque texel a little further inwards wins.
     * Authored translucency is the same at every depth and is kept. */
    float2 faceUv = v.uv;
    if (meshUnfold < 0.5)
        faceUv = mesh_repeat_uv(v.uv);
    float4 texel = image.Sample(textureSampler, faceUv);
    /* Nothing further inwards can win over an opaque texel. */
    if (texel.a < 0.98) {
        float4 nearTexel = image.SampleLevel(textureSampler,
            faceUv + v.inwardUv * 1.5, 0.0);
        float4 midTexel = image.SampleLevel(textureSampler,
            faceUv + v.inwardUv * 3.5, 0.0);
        float4 farTexel = image.SampleLevel(textureSampler,
            faceUv + v.inwardUv * 6.0, 0.0);
        if (nearTexel.a > texel.a + 0.02)
            texel = nearTexel;
        if (midTexel.a > texel.a + 0.02)
            texel = midTexel;
        if (farTexel.a > texel.a + 0.02)
            texel = farTexel;
    }
    if (meshTintReplace > 0.5)
        texel = float4(texel.aaa, texel.a);
    texel = float4(texel.rgb * meshTint.rgb, texel.a) * meshTint.a;
    float4 color = texel *
        (weight * transition_alpha(v.uv) * projected_mask_alpha(flatIn));
    if (depthOutput.x > 0.5) {
        if ((color.a - 0.5) < 0.0) discard;
        return reflection_surface(v.clipPos, v.worldPosition,
                                  v.surfaceNormal, color);
    }
    if ((dot(mirrorClip.xyz, v.worldPosition) + mirrorClip.w) < 0.0) discard;
    if (color.a < 0.0039215686)
        discard;
    float3 normal = normalize(v.surfaceNormal);
    if (lightingEnabled != 0) {
        /* A wall grazed by a light would shadow itself in stripes. Look the
         * shadow up slightly outside the solid, on the exact plane of the
         * triangle rather than on the smoothed normal. */
        float3 geometric = cross(ddx(v.worldPosition), ddy(v.worldPosition));
        float3 plane = dot(geometric, geometric) > 0.0000001
            ? normalize(geometric) : normal;
        if (dot(plane, normal) < 0.0)
            plane = -plane;
        float handedness = mapDx.x * mapDy.y - mapDy.x * mapDx.y < 0.0
            ? -1.0 : 1.0;
        float3 tangentU = (worldDx * mapDy.y - worldDy * mapDx.y) * handedness;
        float3 tangentV = (worldDy * mapDx.x - worldDx * mapDy.x) * handedness;
        return light_surface(color, v.worldPosition, normal,
            v.worldPosition + plane * 3.0, plane, v.mapUv, mapLod, tangentU,
            tangentV);
    }
    if (materialPrimary.y > 0.5)
        return light_surface(color, v.worldPosition, normal, v.worldPosition,
            normal, v.mapUv, mapLod, normal, normal);
    /* With scene lighting off the walls still need to read as depth. A 3D
     * Object still shows the diffuse map of its material. */
    if (meshUnfold < 0.5 && materialMapFlags.x > 0.5)
        color.rgb *= sample_material_tile(0, v.mapUv, mapLod).rgb;
    float facing = abs(dot(normal,
        normalize(cameraWorldPosition - v.worldPosition)));
    return float4(color.rgb * (0.45 + 0.35 * facing), color.a);
}
float4 PSMesh(MeshDataOut v) : TARGET
{
    float4 shaded = PSMeshShaded(v);
    if (depthOutput.x > 0.5 || aoAmount <= 0.0)
        return shaded;
    float occlusion = lerp(1.0, aoAtlas.SampleLevel(aoSampler, v.aoUv, 0.0).r,
                           saturate(aoAmount));
    return float4(shaded.rgb * occlusion, shaded.a);
}
technique Mesh { pass { vertex_shader = VSMesh(v); pixel_shader = PSMesh(v); } }
/* A live scene over the surface it was chosen for. A pass of its own, on the
 * depth of the mesh, as Mesh has no texture unit left. It needs the vertex
 * shader of Mesh: another one's depth could differ. */
uniform float4 surfacePicture;     /* part of the scene 0..1 of the uv shows, and where */
uniform float surfaceDark = 0.0;   /* the scene has no picture yet */
uniform float2 surfaceTexels;
float4 PSSurface(MeshDataOut v) : TARGET
{
    if ((dot(mirrorClip.xyz, v.worldPosition) + mirrorClip.w) < 0.0) discard;
    /* The housing of a curved screen has its uv far outside. */
    if ((v.mapUv.x + 0.5) < 0.0) discard;
    if (depthOutput.x > 0.5)
        return view_depth(v.clipPos);
    float2 at = (v.mapUv - 0.5) * surfacePicture.xy + 0.5 - surfacePicture.zw;
    float2 stepX = ddx(at);
    float2 stepY = ddy(at);
    float2 pixel = max(abs(stepX) + abs(stepY), float2(0.0000001, 0.0000001));
    float2 inside = saturate(min(at, 1.0 - at) / pixel + 0.5);
    /* A screen of its own light: dark where the scene has nothing. */
    float4 color = float4(0.0, 0.0, 0.0, 0.0);
    if (surfaceDark < 0.5) {
        /* The scene has no mip levels: average what the pixel covers. */
        float2 footprint = pixel * surfaceTexels;
        if (max(footprint.x, footprint.y) > 1.25) {
            for (int y = 0; y < 4; ++y) {
                for (int x = 0; x < 4; ++x)
                    color += image.SampleLevel(textureSampler, at +
                        stepX * ((float(x) - 1.5) * 0.25) +
                        stepY * ((float(y) - 1.5) * 0.25), 0.0);
            }
            color *= 0.0625;
        } else {
            color = image.SampleLevel(textureSampler, at, 0.0);
        }
        color *= inside.x * inside.y;
    }
    VertDataOut flatIn;
    flatIn.pos = v.pos;
    flatIn.uv = v.uv;
    flatIn.clipPos = v.clipPos;
    return float4(color.rgb, 1.0) *
        (weight * transition_alpha(v.uv) * projected_mask_alpha(flatIn));
}
technique Surface { pass { vertex_shader = VSMesh(v); pixel_shader = PSSurface(v); } }
)";

static const char *gpu_extrusion_mesh_effect_source(bool with_shadows)
{
    if (with_shadows) {
        static const std::string shadowed =
            build_gpu_lit_layer_copy_effect_source(true) +
            kGpuExtrusionMeshSnippet;
        return shadowed.c_str();
    }
    static const std::string unshadowed =
        build_gpu_lit_layer_copy_effect_source(false) +
        kGpuExtrusionMeshSnippet;
    return unshadowed.c_str();
}

/* Requires an active graphics context. The returned pointer stays valid for the
 * process lifetime, as queued shader compile jobs require. */
static const char *gpu_lit_layer_copy_effect_source(bool with_shadows)
{
    if (with_shadows) {
        static const std::string shadowed =
            build_gpu_lit_layer_copy_effect_source(true);
        return shadowed.c_str();
    }
    static const std::string unshadowed =
        build_gpu_lit_layer_copy_effect_source(false);
    return unshadowed.c_str();
}

/* Alpha-aware shadow depth writer shared by planar maps and the six viewports
 * of a Point-light 3x2 atlas. The real Z attachment chooses the nearest
 * caster; Point maps store normalized radial distance for direction-based
 * atlas lookup in the lighting pass. */
static constexpr const char *kGpuShadowMapEffect = R"(
uniform texture2d image;
uniform float4x4 shadowViewProj;
uniform float3 planeOrigin;
uniform float3 planeAxisU;
uniform float3 planeAxisV;
/* Extrusion walls are a mesh in layer units on the three basis vectors. */
uniform float3 planeAxisW;
uniform int meshShadow;
uniform float4 meshUvTransform;
uniform float opacity;
uniform float casterId;
uniform float alphaCutoff;
uniform int conservativeAlpha;
/* Alpha Shadows: a texel casts with the probability of its coverage, so the
 * receiver's filtering turns partial coverage into a lighter shadow. */
uniform int alphaHashed;
uniform float2 sourceTexelSize;
uniform int pointShadow;
uniform int pointShadowFace;
uniform float3 pointLightPosition;
uniform float pointShadowFar;
uniform int shadowKind;
uniform float3 shadowRight;
uniform float3 shadowUp;
uniform float3 shadowForward;
uniform float2 shadowProjectionCenter;
uniform float2 shadowProjectionSpan;
uniform float shadowNear;
uniform float shadowFar;
sampler_state textureSampler { Filter = Linear; AddressU = Clamp; AddressV = Clamp; };
struct VertDataIn { float4 pos : POSITION; float2 uv : TEXCOORD0; };
struct VertDataOut { float4 pos : POSITION; float2 uv : TEXCOORD0; float4 lightClip : TEXCOORD1; float3 worldPosition : TEXCOORD2; };
float3 point_shadow_face_projection(int faceIndex, float3 direction)
{
    if (faceIndex == 0) return float3(-direction.z, -direction.y,  direction.x);
    if (faceIndex == 1) return float3( direction.z, -direction.y, -direction.x);
    if (faceIndex == 2) return float3( direction.x,  direction.z,  direction.y);
    if (faceIndex == 3) return float3( direction.x, -direction.z, -direction.y);
    if (faceIndex == 4) return float3( direction.x, -direction.y,  direction.z);
    return float3(-direction.x, -direction.y, -direction.z);
}
VertDataOut VSShadow(VertDataIn v)
{
    VertDataOut o;
    float3 worldPosition = planeOrigin + planeAxisU * v.uv.x + planeAxisV * v.uv.y;
    if (meshShadow != 0)
        worldPosition = planeOrigin + planeAxisU * v.pos.x +
            planeAxisV * v.pos.y + planeAxisW * v.pos.z;
    o.lightClip = mul(float4(worldPosition, 1.0), shadowViewProj);
    if (pointShadow != 0) {
        float3 faceProjection = point_shadow_face_projection(
            pointShadowFace, worldPosition - pointLightPosition);
        /* Point-atlas XY/W is authored directly from the signed cube face.
         * Its clip Z must come from that same convention. Combining the Qt
         * perspective-matrix Z with the manual face W can place every vertex
         * outside D3D's 0..W clip range while the CPU draw loop still reports
         * success. Face depth is monotonic with radial distance for one ray,
         * so it also gives the Z24 attachment the correct nearest-caster
         * ordering without a second matrix convention. */
        float faceDepth = clamp(faceProjection.z /
            max(pointShadowFar, 0.0001), 0.0, 1.0);
        o.pos = float4(faceProjection.xy,
                       faceDepth * faceProjection.z,
                       faceProjection.z);
    } else {
        /* Spot and Parallel maps are projected explicitly in the same
         * light-space basis used by the receiver. This avoids backend-specific
         * matrix packing and OpenGL-vs-D3D clip conventions entirely. */
        float3 relative = worldPosition - pointLightPosition;
        float depth = dot(relative, shadowForward);
        float2 localPoint = float2(dot(relative, shadowRight),
                                   dot(relative, shadowUp));
        float2 halfSpan = max(shadowProjectionSpan * 0.5,
                              float2(0.0001, 0.0001));
        float normalizedDepth = (depth - shadowNear) /
            max(shadowFar - shadowNear, 0.0001);
        float2 ndcXY;
        if (shadowKind == 1) {
            float safeDepth = max(depth, 0.000001);
            ndcXY = (localPoint - shadowProjectionCenter) /
                max(halfSpan * safeDepth, float2(0.0001, 0.0001));
            o.pos = float4(ndcXY * safeDepth,
                           normalizedDepth * safeDepth, safeDepth);
        } else {
            ndcXY = (localPoint - shadowProjectionCenter) / halfSpan;
            o.pos = float4(ndcXY, normalizedDepth, 1.0);
        }
        o.lightClip = float4(ndcXY, normalizedDepth, 1.0);
    }
    o.uv = meshShadow != 0
        ? meshUvTransform.xy + v.uv * meshUvTransform.zw : v.uv;
    o.worldPosition = worldPosition;
    return o;
}
/* A mesh UV outside the fill raster repeats, as the material maps do.
 * Clamping it would read the raster's transparent border as coverage. */
float2 mesh_repeat_uv(float2 uv)
{
    float2 size = max(abs(meshUvTransform.zw), float2(0.000001, 0.000001));
    float2 raw = (uv - meshUvTransform.xy) / size;
    if (raw.x < -0.001 || raw.x > 1.001)
        raw.x = frac(raw.x);
    if (raw.y < -0.001 || raw.y > 1.001)
        raw.y = frac(raw.y);
    return meshUvTransform.xy + raw * size;
}
float4 PSShadow(VertDataOut v) : TARGET
{
    float2 faceUv = v.uv;
    if (meshShadow != 0)
        faceUv = mesh_repeat_uv(v.uv);
    float alpha = image.Sample(textureSampler, faceUv).a;
    if (conservativeAlpha != 0) {
        /* Text/Clock/Ticker are alpha-cutout planes. Under strong shadow-map
         * minification a five-point quincunx can still miss a thin diagonal or
         * one-pixel stem between taps. Resolve a full 4x4 projected footprint
         * only for text-like casters and retain the maximum alpha. The extra
         * half-texel dilation closes coverage gaps without changing ordinary
         * Shape/Image/Video shadow cost. */
        float2 footprint = max(
            float2(fwidth(v.uv.x), fwidth(v.uv.y)), sourceTexelSize);
        float2 radius = footprint * 0.5 + sourceTexelSize * 0.5;
        for (int sampleY = 0; sampleY < 4; ++sampleY) {
            float offsetY = (float(sampleY) / 3.0 * 2.0 - 1.0) * radius.y;
            for (int sampleX = 0; sampleX < 4; ++sampleX) {
                float offsetX = (float(sampleX) / 3.0 * 2.0 - 1.0) * radius.x;
                alpha = max(alpha, image.Sample(textureSampler,
                    faceUv + float2(offsetX, offsetY)).a);
            }
        }
    }
    alpha *= opacity;
    float effectiveCutoff = conservativeAlpha != 0
        ? min(alphaCutoff, 0.0005) : alphaCutoff;
    if (alphaHashed != 0) {
        /* Hash of the light-space cell (about one shadow-map texel) and the
         * caster, stable from frame to frame. */
        float2 cell = floor(v.lightClip.xy / max(abs(v.lightClip.w), 0.000001) *
            1024.0);
        float hashed = frac(sin(dot(cell + casterId * 0.618,
            float2(12.9898, 78.233))) * 43758.5453);
        effectiveCutoff = max(effectiveCutoff, hashed);
    }
    if (alpha < effectiveCutoff)
        discard;
    float depth = pointShadow != 0
        ? length(v.worldPosition - pointLightPosition) /
            max(pointShadowFar, 0.0001)
        : v.lightClip.z;
    return float4(clamp(depth, 0.0, 1.0), casterId, 0.0, 1.0);
}
technique Draw { pass { vertex_shader = VSShadow(v); pixel_shader = PSShadow(v); } }
)";


static constexpr const char *kGpuAdjustmentMixEffect = R"(
uniform float4x4 ViewProj;
uniform texture2d originalImage;
uniform texture2d effectedImage;
uniform texture2d coverageImage;
uniform texture2d transitionMatte;
uniform float amount;
uniform int blendMode;
uniform int coverageInvert;
uniform float wipeProgress;
uniform float wipeSoftness;
uniform int wipeDirection;
uniform int transitionType;
uniform int blocksColumns;
uniform int blocksRows;
uniform float randomSeed;
uniform int transitionMatteEnabled;
uniform int imageChannel;
uniform int transitionInvert;
uniform int transitionClockwise;
uniform float2 transitionCenter;
uniform float transitionRotation;
uniform float transitionAspect;
uniform int transitionProfile;
sampler_state textureSampler { Filter = Linear; AddressU = Clamp; AddressV = Clamp; };
struct VertDataIn { float4 pos : POSITION; float2 uv : TEXCOORD0; };
struct VertDataOut { float4 pos : POSITION; float2 uv : TEXCOORD0; };
VertDataOut VSDefault(VertDataIn v){VertDataOut o;o.pos=mul(float4(v.pos.xyz,1.0),ViewProj);o.uv=v.uv;return o;}
float hash21(float2 p){p=frac(p*float2(123.34,456.21));p+=dot(p,p+45.32+randomSeed);return frac(p.x*p.y);}
float transition_alpha(float2 uv)
{
 float r=clamp(wipeProgress,0.0,1.0);if(r>=0.999999)return 1.0;float f=max(wipeSoftness,0.000001);float a=1.0;
 if(transitionType==14){float2 c=floor(uv*float2(max(blocksColumns,1),max(blocksRows,1)));float t=hash21(c);if(transitionInvert!=0)t=1.0-t;a=smoothstep(t-f,t+f,r);}
 else if(transitionType==15){float m=uv.x;if(transitionMatteEnabled!=0){float4 x=transitionMatte.Sample(textureSampler,uv);m=imageChannel==1?x.a:imageChannel==2?x.r:imageChannel==3?x.g:imageChannel==4?x.b:dot(x.rgb,float3(0.2126,0.7152,0.0722));}if(transitionInvert!=0)m=1.0-m;a=smoothstep(m-f,m+f,r);}
 else if(transitionType==16){float2 p=uv-transitionCenter;float x=frac(atan2(p.y,p.x)/6.28318530718+0.5+transitionRotation/360.0+1.0);if(transitionClockwise==0)x=1.0-x;if(transitionInvert!=0)x=1.0-x;a=smoothstep(x-f,x+f,r);}
 else if(transitionType==17){float2 p=(uv-transitionCenter)*2.0;p.x*=max(transitionAspect,0.01);float d=length(p)/1.41421356;if(transitionProfile==1)d=max(abs(p.x),abs(p.y));else if(transitionProfile==2)d=(abs(p.x)+abs(p.y))*0.5;d=clamp(d,0.0,1.0);if(transitionInvert!=0)d=1.0-d;a=smoothstep(d-f,d+f,r);}
 else if(transitionType==18){float2 p=uv-transitionCenter;float z=transitionRotation*0.01745329252;float2 q=float2(p.x*cos(z)-p.y*sin(z),p.x*sin(z)+p.y*cos(z));q.x*=max(transitionAspect,0.01);float m=q.x+0.5;if(transitionProfile==1)m=length(q)*1.41421356;else if(transitionProfile==2)m=abs(q.x)+abs(q.y);m=clamp(m,0.0,1.0);if(transitionInvert!=0)m=1.0-m;a=smoothstep(m-f,m+f,r);}
 else if(wipeDirection!=0){if(wipeDirection==2){float e=1.0-r;a=smoothstep(e,e+f,uv.x);}else if(wipeDirection==3){float e=1.0-r;a=smoothstep(e,e+f,uv.y);}else if(wipeDirection==4)a=1.0-smoothstep(r-f,r,uv.y);else a=1.0-smoothstep(r-f,r,uv.x);}
 return clamp(a,0.0,1.0);
}
//FXM_BLEND_MODES
float4 PSMix(VertDataOut v):TARGET{float4 a=originalImage.Sample(textureSampler,v.uv);float4 b=effectedImage.Sample(textureSampler,v.uv);float coverage=step(0.5,clamp(coverageImage.Sample(textureSampler,v.uv).a,0.0,1.0));if(coverageInvert!=0)coverage=1.0-coverage;float aa=clamp(a.a,0.0,1.0);float ba=clamp(b.a,0.0,1.0);float3 ac=aa>0.000001?a.rgb/aa:float3(0.0,0.0,0.0);float3 bc=ba>0.000001?b.rgb/ba:float3(0.0,0.0,0.0);float3 blended=fxm_blend(ac,bc,blendMode);/* Process the existing artwork only inside the adjustment coverage. The editor checkerboard is not part of either texture, so it cannot be blurred or color-corrected. *//* The effect is evaluated from the complete lower composite. Inside the
coverage use the effected alpha as well as its color, otherwise blur kernels
are clipped back to the original per-pixel alpha and crossing text/shapes only
blur partially. Color-only effects keep the same alpha naturally. */float4 inside=float4(blended*ba,ba);float t=clamp(amount*coverage*transition_alpha(v.uv),0.0,1.0);float4 result=lerp(a,inside,t);/* Preserve effect-generated pixels that expand beyond the adjustment bounds (drop shadow, glow, bloom, blur tails). Only the alpha newly created by the effect is admitted outside coverage, so opaque background pixels outside the adjustment region are not recolored. */float halo=0.0;return lerp(result,b,halo);}
technique Draw{pass{vertex_shader = VSDefault(v);pixel_shader = PSMix(v);}}
)";

static constexpr const char *kGpuAdjustmentCoverageEffect = R"(
uniform float4x4 ViewProj;
struct VertDataIn { float4 pos : POSITION; float2 uv : TEXCOORD0; };
struct VertDataOut { float4 pos : POSITION; float2 uv : TEXCOORD0; };
VertDataOut VSDefault(VertDataIn v){VertDataOut o;o.pos=mul(float4(v.pos.xyz,1.0),ViewProj);o.uv=v.uv;return o;}
float4 PSCoverage(VertDataOut v):TARGET{return float4(1.0,1.0,1.0,1.0);}
technique Draw{pass{vertex_shader = VSDefault(v);pixel_shader = PSCoverage(v);}}
)";

static constexpr const char *kGpuPrimitiveShapeEffect = R"(
uniform float4x4 ViewProj;
uniform int shapeType;
uniform float2 surfaceSize;
uniform float2 shapeSize;
uniform float2 shapeOffset;
uniform float4 cornerRadii;
uniform float4 fillColor;
uniform float4 strokeColor;
uniform float strokeWidth;
uniform int strokeAlignment;
uniform int strokeOnFront;
uniform float starInnerRadius;
uniform float starOuterRadius;
uniform int vertexCount;
struct VertDataIn { float4 pos : POSITION; float2 uv : TEXCOORD0; };
struct VertDataOut { float4 pos : POSITION; float2 uv : TEXCOORD0; };
VertDataOut VSDefault(VertDataIn v) { VertDataOut o; o.pos = mul(float4(v.pos.xyz, 1.0), ViewProj); o.uv = v.uv; return o; }
float coverage(float distanceValue, float aa) { return 1.0 - smoothstep(-aa, aa, distanceValue); }
float sdRoundBox(float2 p, float2 b, float4 radii) {
    float radius = p.x < 0.0
        ? (p.y < 0.0 ? radii.x : radii.w)
        : (p.y < 0.0 ? radii.y : radii.z);
    radius = min(max(radius, 0.0), min(b.x, b.y));
    float2 q = abs(p) - b + radius;
    return min(max(q.x, q.y), 0.0) + length(max(q, 0.0)) - radius;
}
float sdEllipse(float2 p, float2 ab) {
    float2 a = max(ab, float2(0.0001, 0.0001));
    return (length(p / a) - 1.0) * min(a.x, a.y);
}
float sdPolygonUnit(float2 p, int n) {
    float halfSector = 3.14159265359 / max(float(n), 3.0);
    float fullSector = halfSector * 2.0;
    float angleFromTop = atan2(p.y, p.x) + 1.57079632679;
    angleFromTop -= floor(angleFromTop / fullSector) * fullSector;
    float sideNormalDelta = angleFromTop - halfSector;
    return length(p) * cos(sideNormalDelta) - cos(halfSector);
}
float sdStarUnit(float2 p, float innerRadius, float outerRadius, int points) {
    float count = max(float(points), 2.0);
    float sector = 3.14159265359 / count;
    float a = atan2(p.y, p.x) + 1.57079632679;
    float k = floor(0.5 + a / sector);
    float local = k * sector - a;
    float radius = fmod(abs(k), 2.0) < 0.5 ? outerRadius : innerRadius;
    return cos(local) * length(p) - radius;
}
float shapeDistance(float2 p, float2 halfSize) {
    if (shapeType == 2)
        return sdEllipse(p, halfSize);
    float minHalf = max(min(halfSize.x, halfSize.y), 0.0001);
    float2 normalized = p / max(halfSize, float2(0.0001, 0.0001));
    if (shapeType == 3)
        return sdPolygonUnit(normalized, 3) * minHalf;
    if (shapeType == 4)
        return sdStarUnit(normalized,
                          clamp(starInnerRadius, 0.0, 1.0),
                          clamp(starOuterRadius, 0.0001, 1.0),
                          max(vertexCount, 2)) * minHalf;
    if (shapeType == 5)
        return sdPolygonUnit(normalized, max(vertexCount, 3)) * minHalf;
    if (shapeType == 6)
        return sdPolygonUnit(normalized, 4) * minHalf;
    return sdRoundBox(p, halfSize, cornerRadii);
}
float4 premultiplied(float4 color, float alphaCoverage) {
    float alpha = color.a * alphaCoverage;
    return float4(color.rgb * alpha, alpha);
}
float4 over(float4 foreground, float4 background) {
    return foreground + background * (1.0 - foreground.a);
}
float4 PSShape(VertDataOut v) : TARGET {
    float2 surfacePoint = v.uv * surfaceSize;
    float2 p = surfacePoint - shapeOffset - shapeSize * 0.5;
    float2 halfSize = max(shapeSize * 0.5, float2(0.0001, 0.0001));
    float d = shapeDistance(p, halfSize);
    float aa = max(fwidth(d), 0.75);
    float fillA = coverage(d, aa);
    float strokeA = 0.0;
    if (strokeWidth > 0.0001) {
        if (strokeAlignment == 0) {
            strokeA = clamp(coverage(d - strokeWidth, aa) - coverage(d, aa), 0.0, 1.0);
        } else if (strokeAlignment == 2) {
            strokeA = clamp(coverage(d, aa) - coverage(d + strokeWidth, aa), 0.0, 1.0);
        } else {
            strokeA = clamp(coverage(d - strokeWidth * 0.5, aa) -
                            coverage(d + strokeWidth * 0.5, aa), 0.0, 1.0);
        }
    }

    float4 fill = premultiplied(fillColor, fillA);
    float4 stroke = premultiplied(strokeColor, strokeA);
    return strokeOnFront != 0 ? over(stroke, fill) : over(fill, stroke);
}
technique Draw { pass { vertex_shader = VSDefault(v); pixel_shader = PSShape(v); } }
)";

/* Compile jobs keep the pointer, so each expanded source lives for good. */
static const char *gpu_blend_shader_source(const char *source)
{
    static std::mutex mutex;
    static std::map<const char *, std::string> expanded;
    std::lock_guard<std::mutex> lock(mutex);
    std::string &result = expanded[source];
    if (result.empty())
        result = fxm_shader_with_blend_modes(source);
    return result.c_str();
}

static constexpr const char *kGpuEffectModeMixEffect = R"(
uniform float4x4 ViewProj;
uniform texture2d originalImage;
uniform texture2d effectedImage;
uniform int blendMode;
sampler_state textureSampler { Filter = Linear; AddressU = Clamp; AddressV = Clamp; };
struct VertDataIn { float4 pos : POSITION; float2 uv : TEXCOORD0; };
struct VertDataOut { float4 pos : POSITION; float2 uv : TEXCOORD0; };
VertDataOut VSDefault(VertDataIn v) { VertDataOut o; o.pos = mul(float4(v.pos.xyz, 1.0), ViewProj); o.uv = v.uv; return o; }
//FXM_BLEND_MODES
float4 PSEffectMode(VertDataOut v) : TARGET
{
    float4 a = originalImage.Sample(textureSampler, v.uv);
    float4 b = effectedImage.Sample(textureSampler, v.uv);
    float3 ac = a.a > 0.000001 ? a.rgb / a.a : float3(0.0, 0.0, 0.0);
    float3 bc = b.a > 0.000001 ? b.rgb / b.a : float3(0.0, 0.0, 0.0);
    float3 mixed = lerp(bc, fxm_composite(ac, bc, 1.0, blendMode, v.uv), clamp(a.a, 0.0, 1.0));
    return float4(clamp(mixed, 0.0, 1.0) * b.a, b.a);
}
technique Draw { pass { vertex_shader = VSDefault(v); pixel_shader = PSEffectMode(v); } }
)";

static constexpr const char *kGpuFrameBlendEffect = R"(
uniform float4x4 ViewProj;
uniform texture2d background;
uniform texture2d foreground;
uniform int blendMode;
uniform float opacity;
sampler_state textureSampler { Filter = Linear; AddressU = Clamp; AddressV = Clamp; };
struct VertDataIn { float4 pos : POSITION; float2 uv : TEXCOORD0; };
struct VertDataOut { float4 pos : POSITION; float2 uv : TEXCOORD0; };
VertDataOut VSDefault(VertDataIn v) { VertDataOut o; o.pos = mul(float4(v.pos.xyz, 1.0), ViewProj); o.uv = v.uv; return o; }
//FXM_BLEND_MODES
float4 PSBlend(VertDataOut v) : TARGET
{
    float4 dst = background.Sample(textureSampler, v.uv);
    float4 src = foreground.Sample(textureSampler, v.uv);
    float da = clamp(dst.a, 0.0, 1.0);
    float sourceAlpha = clamp(src.a, 0.0, 1.0);
    float layerOpacity = clamp(opacity, 0.0, 1.0);
    float sa = sourceAlpha * layerOpacity;
    float3 cb = da > 0.000001 ? dst.rgb / da : float3(0.0, 0.0, 0.0);
    float3 cs = sourceAlpha > 0.000001 ? src.rgb / sourceAlpha : float3(0.0, 0.0, 0.0);
    if (blendMode == 6)
        return fxm_noise(v.uv) < sa ? float4(cs, 1.0) : dst;
    if (blendMode == 27) return dst * sa;
    if (blendMode == 28) return dst * (fxm_lum(cs) * sa);
    if (blendMode == 29) return dst * (1.0 - sa);
    if (blendMode == 30) return dst * (1.0 - fxm_lum(cs) * sa);
    if (blendMode == 31) {
        float total = min(sa + da, 1.0);
        float3 sum = (src.rgb * layerOpacity + dst.rgb) * (total / max(sa + da, 0.000001));
        return float4(clamp(sum, 0.0, total), total);
    }
    float3 blended = fxm_blend(cb, cs, blendMode);
    float outA = sa + da * (1.0 - sa);
    // AE-style source-over composition in premultiplied-alpha space.
    // The foreground texture is already premultiplied by sourceAlpha, so its
    // RGB contribution must also be scaled by the animated layer opacity.
    // Without this, lowering opacity only changed alpha while RGB stayed at
    // full strength, making Screen/Add layers look opaque in Preview/Program
    // and preventing the canvas checkerboard from showing through correctly.
    float3 effectiveSrc = src.rgb * layerOpacity;
    float3 outRGB = dst.rgb * (1.0 - sa) +
                    effectiveSrc * (1.0 - da) +
                    blended * (sa * da);
    return float4(clamp(outRGB, 0.0, 1.0), clamp(outA, 0.0, 1.0));
}
technique Draw { pass { vertex_shader = VSDefault(v); pixel_shader = PSBlend(v); } }
)";

static constexpr const char *kGpuExternalBackgroundEffect = R"(
uniform float4x4 ViewProj;
uniform texture2d background;
uniform float4x4 localToBackground;
uniform float2 backgroundSize;
uniform float2 logicalSize;
uniform float4 backgroundRect;
uniform float4 titleBackground;
uniform int mappingMode;
sampler_state textureSampler { Filter = Linear; AddressU = Clamp; AddressV = Clamp; };
struct VertDataIn { float4 pos : POSITION; float2 uv : TEXCOORD0; };
struct VertDataOut { float4 pos : POSITION; float2 uv : TEXCOORD0; };
VertDataOut VSDefault(VertDataIn v) { VertDataOut o; o.pos = mul(float4(v.pos.xyz, 1.0), ViewProj); o.uv = v.uv; return o; }
float4 PSBackground(VertDataOut v) : TARGET
{
    float2 pixel;
    if (mappingMode == 0) {
        pixel = backgroundRect.xy + v.uv * backgroundRect.zw;
    } else {
        float4 mapped = mul(float4(v.uv * logicalSize, 0.0, 1.0), localToBackground);
        pixel = mapped.xy;
    }
    float2 size = max(backgroundSize, float2(1.0, 1.0));
    float2 uv = pixel / size;
    float inside = step(0.0, uv.x) * step(0.0, uv.y) *
                   step(uv.x, 1.0) * step(uv.y, 1.0);
    float4 dst = background.Sample(textureSampler, clamp(uv, 0.0, 1.0)) * inside;
    return titleBackground + dst * (1.0 - titleBackground.a);
}
technique Draw { pass { vertex_shader = VSDefault(v); pixel_shader = PSBackground(v); } }
)";

static constexpr const char *kGpuMaskEffect = R"(
uniform float4x4 ViewProj;
uniform texture2d image;
uniform texture2d maskImage;
uniform int maskMode;
sampler_state textureSampler { Filter = Linear; AddressU = Clamp; AddressV = Clamp; };
struct VertDataIn { float4 pos : POSITION; float2 uv : TEXCOORD0; };
struct VertDataOut { float4 pos : POSITION; float2 uv : TEXCOORD0; };
VertDataOut VSDefault(VertDataIn v) { VertDataOut o; o.pos = mul(float4(v.pos.xyz, 1.0), ViewProj); o.uv = v.uv; return o; }
float4 PSMask(VertDataOut v) : TARGET
{
    float4 src = image.Sample(textureSampler, v.uv);
    float4 m = maskImage.Sample(textureSampler, v.uv);
    float maskValue = m.a;
    if (maskMode == 3 || maskMode == 4) {
        float3 straight = m.a > 0.000001 ? m.rgb / m.a : float3(0.0, 0.0, 0.0);
        maskValue = dot(straight, float3(0.2126, 0.7152, 0.0722)) * m.a;
    }
    /* Clipping mattes consume geometric artwork coverage. Their mask graph is
     * rendered at full compositor opacity, so modes 5/6 remain channel-
     * compatible with Alpha/Inverse Alpha here while ignoring the source
     * layer's animated opacity. Intrinsic image transparency and anti-aliased
     * shape/text edges remain part of the coverage. Visible-base artwork is
     * rendered separately with its normal opacity by composite_clipping_base(). */
    if (maskMode == 2 || maskMode == 4 || maskMode == 6)
        maskValue = 1.0 - maskValue;
    return src * clamp(maskValue, 0.0, 1.0);
}
technique Draw { pass { vertex_shader = VSDefault(v); pixel_shader = PSMask(v); } }
)";


struct ExtensionImageTexture {
    gs_texture_t *texture = nullptr;
    qint64 modified_msecs = 0;
    qint64 file_size = -1;
    uint64_t last_used = 0;
    ~ExtensionImageTexture()
    {
        if (texture)
            gs_texture_destroy(texture);
    }
};

static std::mutex g_extension_image_texture_mutex;
static std::unordered_map<std::string, std::unique_ptr<ExtensionImageTexture>>
    g_extension_image_textures;
static uint64_t g_extension_image_texture_tick = 0;
static constexpr std::size_t kMaxExtensionImageTextures = 64;

static void clear_extension_image_textures_locked()
{
    g_extension_image_textures.clear();
    g_extension_image_texture_tick = 0;
}

static void clear_extension_image_textures()
{
    std::lock_guard<std::mutex> lock(g_extension_image_texture_mutex);
    clear_extension_image_textures_locked();
}

static gs_texture_t *extension_image_texture(const QString &absolute_path)
{
    if (absolute_path.trimmed().isEmpty())
        return nullptr;
    const QFileInfo info(absolute_path);
    if (!info.isFile() || !info.isReadable())
        return nullptr;
    const QString canonical = info.canonicalFilePath().isEmpty()
        ? info.absoluteFilePath() : info.canonicalFilePath();
    const std::string key = canonical.toUtf8().constData();
    const qint64 modified = info.lastModified().toMSecsSinceEpoch();
    const qint64 fileSize = info.size();

    std::lock_guard<std::mutex> lock(g_extension_image_texture_mutex);
    auto found = g_extension_image_textures.find(key);
    if (found != g_extension_image_textures.end()) {
        if (found->second->modified_msecs == modified &&
            found->second->file_size == fileSize) {
            found->second->last_used = ++g_extension_image_texture_tick;
            return found->second->texture;
        }
        g_extension_image_textures.erase(found);
    }

    auto entry = std::make_unique<ExtensionImageTexture>();
    // OBS 33 removed the old gs_image_file ABI. Decode the first frame with
    // Qt and upload straight-alpha RGBA through the stable graphics API.
    QImageReader reader(canonical);
    const QImage pixels = reader.read().convertToFormat(QImage::Format_RGBA8888);
    if (pixels.isNull())
        return nullptr;
    const uint8_t *planes[] = { pixels.constBits() };
    entry->texture = gs_texture_create(static_cast<uint32_t>(pixels.width()),
                                       static_cast<uint32_t>(pixels.height()),
                                       GS_RGBA, 1, planes, 0);
    if (!entry->texture)
        return nullptr;
    entry->modified_msecs = modified;
    entry->file_size = fileSize;
    entry->last_used = ++g_extension_image_texture_tick;
    gs_texture_t *texture = entry->texture;
    g_extension_image_textures.emplace(key, std::move(entry));

    while (g_extension_image_textures.size() > kMaxExtensionImageTextures) {
        auto oldest = g_extension_image_textures.end();
        for (auto it = g_extension_image_textures.begin();
             it != g_extension_image_textures.end(); ++it) {
            if (it->first == key)
                continue;
            if (oldest == g_extension_image_textures.end() ||
                it->second->last_used < oldest->second->last_used)
                oldest = it;
        }
        if (oldest == g_extension_image_textures.end())
            break;
        g_extension_image_textures.erase(oldest);
    }
    return texture;
}

struct TitleGpuRenderSession {
    /* The ray traced renderer of a virtual set (gpu-flux-raytrace.inc). */
    std::shared_ptr<void> flux_raytrace;
    /* Its picture still gains samples: a still graphic is drawn again. */
    bool flux_refining = false;
    /* The set is still loaded beside the drawing: the picture is without it. */
    bool flux_loading = false;
    /* Something it is drawn with (the denoiser) is still made. */
    bool flux_unready = false;
    /* Format of the intermediate colour surfaces; see gpu_title_needs_hdr(). */
    gs_color_format color_format = GS_BGRA;
    /* 8-bit result of a floating-point destination composite. */
    gs_texrender_t *hdr_resolve_target = nullptr;
    struct LayerRaster {
        std::string key;
        std::string content_fingerprint;
        uint64_t content_fingerprint_revision = std::numeric_limits<uint64_t>::max();
        /* Same, for the layer with its effect stack (effect output cache). */
        std::string effect_fingerprint;
        /* The authored content of a scene mask's layer (its fill, prepared as
         * an auxiliary input), for one revision of one title. */
        std::string auxiliary_fingerprint;
        std::string auxiliary_fingerprint_title;
        uint64_t auxiliary_fingerprint_revision = std::numeric_limits<uint64_t>::max();
        std::string effect_cache_key;
        QImage pending_image;
        /* First-publication safety net for GPU text. The compatibility raster
         * is prepared on the model thread only while no prior texture exists,
         * so a transient glyph-buffer failure can publish the exact current
         * frame immediately instead of retaining an older compositor frame. */
        QImage gpu_text_fallback_image;
        QPointF gpu_text_fallback_origin;
        double gpu_text_fallback_logical_width = 0.0;
        double gpu_text_fallback_logical_height = 0.0;
        QRectF gpu_text_fallback_layer_box_rect;
        QRectF gpu_text_fallback_image_clip_rect;
        QPointF origin;
        double logical_width = 0.0;
        double logical_height = 0.0;
        double base_box_width = 1.0;
        double base_box_height = 1.0;
        QRectF layer_box_rect;
        QRectF image_clip_rect;
        bool pending_upload = false;
        bool gpu_text = false;
        std::unique_ptr<fxm::gpu_text::Layer> text_layer;
        /* Dynamic text revisions keep only shaped-layout references and a
         * cluster/UTF-8 remap. Glyph indices from an old cue/clock value are
         * never reused by the new layout. */
        ImmutableTextLayout text_animation_layout;
        TextAnimatorContentChange text_animation_change;
        double text_animation_change_local_time = 0.0;
        bool gpu_primitive = false;
        int primitive_shape_type = 0;
        int primitive_vertex_count = 0;
        float primitive_inner_radius = 0.2f;
        float primitive_outer_radius = 0.5f;
        float primitive_stroke_width = 0.0f;
        int primitive_stroke_alignment = 1;
        bool primitive_stroke_on_front = true;
        double primitive_shape_width = 0.0;
        double primitive_shape_height = 0.0;
        double primitive_padding = 0.0;
        uint32_t primitive_fill_color = 0xFFFFFFFFu;
        uint32_t primitive_stroke_color = 0x00000000u;
        std::array<float, 4> primitive_corner_radii {0.0f, 0.0f, 0.0f, 0.0f};
        gs_texture_t *texture = nullptr;
        gs_texrender_t *primitive_targets[2] = {nullptr, nullptr};
        int primitive_active_target = -1;
        gs_texrender_t *effect_cache = nullptr;
        uint64_t effect_cache_last_used = 0;
        /* Free-transform geometry is immutable for ordinary ticker playback.
         * Keep it GPU-resident and rebuild only when the quad, raster bounds or
         * evaluated transform actually changes. */
        gs_vertbuffer_t *transform_grid = nullptr;
        std::string transform_grid_key;
        GpuExtrusionBuffers extrusion_mesh;
        std::string extrusion_mesh_key;
        GpuMeshPlacement mesh_placement;
        /* The shadow pass and the colour pass both need a chart's outline for
         * the same frame; computing it is a full chart layout. */
        double chart_outline_time = -1.0;
        uint64_t chart_outline_revision = ~0ull;
        QSizeF chart_outline_box;
        QPainterPath chart_outline;
        std::string chart_outline_key;
        std::shared_ptr<const SolidTextOutline> solid_text;
        uint32_t width = 0;
        uint32_t height = 0;
    };

    /* Prebuilt chart solids by layer id, the workers that build them, and
     * the GPU memory their uploaded frames hold. */
    std::unordered_map<std::string, std::shared_ptr<ChartMeshPrebuild>>
        chart_mesh_prebuilds;
    std::shared_ptr<ChartMeshWorkerPool> chart_mesh_pool;
    std::size_t chart_mesh_gpu_bytes = 0;

    struct CachedFrameTexture {
        std::unique_ptr<fxm::rendering::ITexture> texture_resource;
        gs_texture_t *texture = nullptr;
        uint32_t width = 0;
        uint32_t height = 0;
        quint64 bytes = 0;
        uint64_t last_used = 0;
    };

    struct RuntimeSceneMaskRaster {
        LayerRaster raster;
        gs_texrender_t *target = nullptr;
    };

    struct MaskTextureCacheEntry {
        std::string key;
        gs_texrender_t *targets[2] = {nullptr, nullptr};
        int active_target = -1;
        uint32_t width = 0;
        uint32_t height = 0;
        uint64_t last_used = 0;
    };

    struct GroupRenderDiagnostics {
        std::chrono::steady_clock::time_point window_started {};
        uint64_t calls = 0;
        uint64_t total_us = 0;
        uint64_t max_us = 0;
        uint64_t child_samples = 0;
        uint64_t target_creations = 0;
        uint64_t silhouette_passes = 0;
        uint64_t slow_frames = 0;
        std::size_t max_child_transform_keyframes = 0;
        std::string max_child_id;
        std::string max_child_name;
        bool initialized = false;
    };

    struct TransitionMatteTexture {
        std::unique_ptr<fxm::rendering::ITexture> texture_resource;
        gs_texture_t *texture = nullptr;
        qint64 modified_msecs = 0;
        qint64 file_size = -1;
        uint32_t width = 0;
        uint32_t height = 0;
        quint64 bytes = 0;
        uint64_t last_used = 0;
    };

    struct AsyncReadbackSlot {
        gs_stagesurf_t *stage = nullptr;
        gs_texrender_t *crop_target = nullptr;
        uint32_t width = 0;
        uint32_t height = 0;
        QRect region;
        uint64_t serial = 0;
        bool pending = false;
    };

    struct ShaderCompileJob {
        std::string id;
        std::string label;
        std::function<bool()> run;
        /* Optional work that runs before the graphics lock is taken. */
        std::function<void()> prepare;
        /* Counts it for the status bar; null: it was compiled before. */
        std::shared_ptr<flux::render::ShaderProgress::Ticket> progress;
    };
