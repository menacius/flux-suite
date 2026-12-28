// Source-local transport. An outgoing Duplicate Source must not uncue its
// counterpart in the incoming scene. Only the video tick mutates playback.
bool title_source_cue(obs_source_t *source, int row)
{
    if (row < -1 || row == std::numeric_limits<int>::max()) return false;
    std::lock_guard<std::mutex> lock(g_title_source_instances_mutex);
    const auto it = g_title_source_instances.find(source);
    if (it == g_title_source_instances.end() || it->second->editor_transport_controlled)
        return false;
    it->second->external_cue_command.store(row < 0 ? -2 : row + 1);
    return true;
}

bool title_source_uncue(obs_source_t *source)
{
    std::lock_guard<std::mutex> lock(g_title_source_instances_mutex);
    const auto it = g_title_source_instances.find(source);
    if (it == g_title_source_instances.end() || it->second->editor_transport_controlled)
        return false;
    it->second->external_cue_command.store(-1);
    return true;
}

bool title_source_join(obs_source_t *source, obs_source_t *other)
{
    TitleSourceData *to = nullptr;
    const TitleSourceData *from = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_title_source_instances_mutex);
        const auto a = g_title_source_instances.find(source);
        const auto b = g_title_source_instances.find(other);
        if (a == g_title_source_instances.end() || b == g_title_source_instances.end())
            return false;
        to = a->second;
        from = b->second;
    }
    if (to == from || to->title_id != from->title_id || to->editor_transport_controlled ||
        from->editor_transport_controlled || from->initial_title_state_pending)
        return false;
    to->playhead = from->playhead;
    to->playing = from->playing;
    to->playback_reverse = from->playback_reverse;
    to->playback_state.store(from->playback_state.load());
    to->cue_phase = from->cue_phase;
    to->cue_outro_end = from->cue_outro_end;
    to->cue_intro_end = from->cue_intro_end;
    to->manual_uncue = from->manual_uncue;
    to->manual_uncue_floor = from->manual_uncue_floor;
    to->waiting_for_cue = from->waiting_for_cue;
    to->active_cue_row = from->active_cue_row;
    to->cue_timer_row = from->cue_timer_row;
    to->cue_timer_elapsed_seconds = from->cue_timer_elapsed_seconds;
    to->cue_timer_started_at = from->cue_timer_started_at;
    to->seen_cue_revision = from->seen_cue_revision;
    to->force_cue_state_sync = from->force_cue_state_sync;
    to->initial_title_state_pending = to->activation_cue_pending = false;
    to->local_cue_control = clone_title_snapshot(from->local_cue_control);
    to->local_cue_authored_revision = from->local_cue_authored_revision;
    to->local_cue_model_revision = from->local_cue_model_revision;
    /* The version on air, not one saved since. */
    to->program_state = from->program_state;
    to->program_state.title = clone_title_snapshot(from->program_state.title);
    to->program_title_generation = from->program_title_generation;
    to->program_identity_cue_revision = from->program_identity_cue_revision;
    to->program_identity_cue_row = from->program_identity_cue_row;
    to->program_identity_revision = from->program_identity_revision;
    to->program_authored_identity = from->program_authored_identity;
    to->program_authored_instance = from->program_authored_instance;
    to->program_render_dirty = true;
    if (to->portrait && !from->portrait) {
        /* What it took over is the landscape design: the same, projected. */
        if (to->local_cue_control)
            if (auto view = project_portrait_title(*to->local_cue_control))
                to->local_cue_control = std::move(view);
        if (to->program_state.title)
            if (auto view = project_portrait_title(*to->program_state.title)) {
                to->program_state.title = std::move(view);
                const int row = to->program_state.title->current_cue_row;
                const auto &ids = to->program_state.title->live_text_row_ids;
                to->program_state.authored_identity = program_cue_identity(
                    to->program_state.title, row,
                    row >= 0 && row < static_cast<int>(ids.size()) ? ids[std::size_t(row)] : std::string());
                to->program_authored_instance = nullptr;
                to->program_identity_revision = std::numeric_limits<uint64_t>::max();
            }
    }
    to->external_cue_command.store(from->external_cue_command.load());
    to->external_cue_active.store(from->external_cue_active.load());
    to->external_cue_ending.store(from->external_cue_ending.load());
    to->external_cue_remaining.store(from->external_cue_remaining.load());
    set_source_output_visible(to, from->output_visible.load(), "joined");
    to->dirty = to->first_frame_pending = true;
    return true;
}

#ifdef FXM_HAS_FLUX_RENDER
/* -1: the user's preference; a host's choice, or FLUX_MOTION_RAYTRACE=0. */
static std::atomic<int> g_ray_tracing{qEnvironmentVariable("FLUX_MOTION_RAYTRACE") == QStringLiteral("0") ? 0 : -1};
static bool ray_tracing_on()
{
    const int choice = g_ray_tracing.load(std::memory_order_relaxed);
    return choice < 0 ? TitlePreferences::ray_tracing_enabled() : choice == 1;
}
static std::atomic<int> g_ray_reconstruction{-1}; /* -1: the preference */
static std::atomic<int> g_upscaling{-1};          /* likewise: upscaler * 8 + quality */
static std::atomic<int> g_ray_passes{2};          /* a program's passes per unfinished frame */
#endif

void title_source_set_live_host()
{
    g_live_host.store(true);
}

void title_source_set_drawn(obs_source_t *source, bool drawn)
{
    std::lock_guard<std::mutex> lock(g_title_source_instances_mutex);
    for (const auto &[instance, data] : g_title_source_instances)
        if (instance == source)
            data->host_draws.store(drawn, std::memory_order_release);
}

void title_source_set_ray_tracing(bool on)
{
#ifdef FXM_HAS_FLUX_RENDER
    if (g_ray_tracing.exchange(on ? 1 : 0) == (on ? 1 : 0))
        return;
    std::lock_guard<std::mutex> lock(g_title_source_instances_mutex);
    for (const auto &[source, data] : g_title_source_instances)
        data->dirty = true;
#else
    UNUSED_PARAMETER(on);
#endif
}

void title_source_set_ray_reconstruction(bool on)
{
#ifdef FXM_HAS_FLUX_RENDER
    if (g_ray_reconstruction.exchange(on ? 1 : 0) == (on ? 1 : 0))
        return;
    std::lock_guard<std::mutex> lock(g_title_source_instances_mutex);
    for (const auto &[source, data] : g_title_source_instances)
        data->dirty = true;
#else
    UNUSED_PARAMETER(on);
#endif
}

bool title_source_ray_reconstruction_installed()
{
#ifdef FXM_HAS_FLUX_RENDER
    return flux::render::Renderer::reconstructionInstalled();
#else
    return false;
#endif
}

void title_source_set_upscaling(int upscaler, int quality)
{
#ifdef FXM_HAS_FLUX_RENDER
    const int wanted = std::clamp(upscaler, 0, 2) * 8 + std::clamp(quality, 0, 4);
    if (g_upscaling.exchange(wanted) == wanted)
        return;
    std::lock_guard<std::mutex> lock(g_title_source_instances_mutex);
    for (const auto &[source, data] : g_title_source_instances)
        data->dirty = true;
#else
    UNUSED_PARAMETER(upscaler);
    UNUSED_PARAMETER(quality);
#endif
}

void title_source_set_ray_passes(int passes)
{
#ifdef FXM_HAS_FLUX_RENDER
    g_ray_passes.store(std::clamp(passes, 1, 4), std::memory_order_relaxed);
#else
    UNUSED_PARAMETER(passes);
#endif
}

bool title_source_upscaler_installed(int upscaler)
{
#ifdef FXM_HAS_FLUX_RENDER
    return flux::render::Renderer::upscalerInstalled(static_cast<flux::render::Upscaler>(upscaler));
#else
    UNUSED_PARAMETER(upscaler);
    return false;
#endif
}

bool title_source_is_preparing(obs_source_t *source)
{
    std::lock_guard<std::mutex> lock(g_title_source_instances_mutex);
    const auto it = g_title_source_instances.find(source);
    if (it == g_title_source_instances.end())
        return false;
    const auto *data = it->second;
    return data->shown_on_display.load(std::memory_order_acquire) &&
           data->output_visible.load(std::memory_order_acquire) && data->diagnostic_successful_render_serial == 0;
}

TitleSourceCueStatus title_source_cue_status(obs_source_t *source)
{
    std::lock_guard<std::mutex> lock(g_title_source_instances_mutex);
    const auto it = g_title_source_instances.find(source);
    if (it == g_title_source_instances.end() || it->second->editor_transport_controlled)
        return {};
    auto *data = it->second;
    return {true, data->external_cue_active.load(), data->external_cue_ending.load(),
            (data->external_cue_command.load() != 0 || data->external_command_in_flight.load()), data->external_cue_remaining.load(),
            data->pending_program_changes.load(std::memory_order_acquire)};
}

static std::shared_ptr<Title> source_external_cue_control(
    TitleSourceData *data, const std::shared_ptr<Title> &authored)
{
    if (!authored || data->editor_transport_controlled) return authored;
    data->external_command_in_flight.store(true);
    const int command = data->external_cue_command.exchange(0);
    if (!command) data->external_command_in_flight.store(false);
    if (data->local_cue_control &&
        (data->local_cue_control->id != authored->id ||
         data->local_cue_authored_revision != authored->cue_revision))
    {
        data->local_cue_control.reset(); // Dock/hotkey commands supersede local transport.
        data->force_cue_state_sync = true;
        // Local and title-wide commands have independent revision sequences.
        data->program_state.command_revision = authored->cue_revision - 1;
    }
    const uint64_t revision = source_model_revision(data);
    if (data->local_cue_control && revision != data->local_cue_model_revision) {
        auto refreshed = clone_title_snapshot(authored);
        copy_title_cue_runtime_state(*refreshed, *data->local_cue_control);
        data->local_cue_control = std::move(refreshed);
        data->local_cue_model_revision = revision;
    }
    if (command) {
        auto control = clone_title_snapshot(authored);
        auto previous = data->local_cue_control ? data->local_cue_control : data->program_state.title;
        if (previous) copy_title_cue_runtime_state(*control, *previous);
        if (command == -1) {
            // Repeated Uncue cannot skip or restart the outro.
            if (data->waiting_for_cue || data->manual_uncue)
                return data->local_cue_control ? data->local_cue_control : authored;
            control->pending_cue_row = -1;
            control->cue_uncue_requested = true;
        } else {
            int row = command == -2 ? control->last_cue_row : command - 1;
            const auto exposed = exposed_text_layers(control);
            if (!exposed.empty()) fxm::live_text::normalize_live_text_rows(control, exposed);
            const int count = live_text_playlist_row_count(*control);
            if (row < 0) row = 0;
            if (row >= count) return data->local_cue_control ? data->local_cue_control : authored;
            apply_live_text_row(control, row);
            control->current_cue_row = row;
            control->last_cue_row = row;
            control->pending_cue_row = -1;
            control->cue_uncue_requested = false;
        }
        control->cue_persistence_transition = false;
        control->cue_persistent_text_columns.clear();
        control->cue_revision = std::max(control->cue_revision, data->seen_cue_revision) + 1;
        data->local_cue_control = std::move(control);
        data->local_cue_authored_revision = authored->cue_revision;
        data->local_cue_model_revision = revision;
        data->force_cue_state_sync = true;
        data->dirty = data->first_frame_pending = true;
    }
    return data->local_cue_control ? data->local_cue_control : authored;
}

struct SourceCueStatusPublication {
    TitleSourceData *data;
    ~SourceCueStatusPublication()
    {
        data->external_cue_active.store(!data->waiting_for_cue);
        data->external_cue_ending.store(data->manual_uncue ||
            data->cue_phase == TitleSourceData::CuePhase::OutroOnly);
        const auto title = data->program_state.title;
        data->external_cue_remaining.store(title ? std::max(0.0, title->duration - data->playhead) : 0.0);
        data->external_command_in_flight.store(false);
    }
};

static void source_proc_cue(void *priv, calldata_t *params)
{
    auto *data = static_cast<TitleSourceData *>(priv);
    long long row = -1;
    calldata_get_int(params, "cue_row", &row);
    const bool accepted = row >= -1 && row < std::numeric_limits<int>::max() &&
        title_source_cue(data->source, static_cast<int>(row));
    calldata_set_bool(params, "accepted", accepted);
}
static void source_proc_uncue(void *priv, calldata_t *params)
{
    calldata_set_bool(params, "accepted", title_source_uncue(static_cast<TitleSourceData *>(priv)->source));
}
static void source_proc_cue_state(void *priv, calldata_t *params)
{
    const auto state = title_source_cue_status(static_cast<TitleSourceData *>(priv)->source);
    auto *data = static_cast<TitleSourceData *>(priv);
    const auto program = std::atomic_load(&data->program_render_title);
    calldata_set_int(params, "cue_row", program ? program->current_cue_row : -1);
    calldata_set_bool(params, "pending_changes", state.active &&
        obs_source_active(data->source) && data->output_visible.load() &&
        data->pending_program_changes.load());
    calldata_set_bool(params, "active", state.active);
    calldata_set_bool(params, "ending", state.ending);
    calldata_set_bool(params, "pending", state.pending);
    calldata_set_float(params, "remaining_seconds", state.remaining_seconds);
}
