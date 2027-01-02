void TitleEditor::step_forward()
{
    if (!title_) return;
    on_playhead_changed(std::min(snap_to_obs_frame(playhead_ + obs_frame_duration()), title_->duration));
}


static void collect_timeline_keyframes(const std::shared_ptr<Layer> &layer,
                                       std::vector<double> &times)
{
    if (!layer) return;
    for (auto prop : timeline_properties(*layer)) {
        for (size_t i = 0; i < prop.keyframe_count(); ++i)
            times.push_back(layer->in_time + prop.keyframe_time(i));
    }
}

void TitleEditor::previous_keyframe()
{
    if (!title_) return;
    std::vector<double> times;
    if (!sel_layer_id_.empty())
        collect_timeline_keyframes(title_->find_layer(sel_layer_id_), times);
    if (times.empty())
        for (const auto &layer : title_->layers) collect_timeline_keyframes(layer, times);

    constexpr double kEpsilon = 1.0 / 240.0;
    double target = -1.0;
    for (double t : times) {
        if (t < playhead_ - kEpsilon)
            target = std::max(target, t);
    }
    if (target >= 0.0) on_playhead_changed(target);
}

void TitleEditor::next_keyframe()
{
    if (!title_) return;
    std::vector<double> times;
    if (!sel_layer_id_.empty())
        collect_timeline_keyframes(title_->find_layer(sel_layer_id_), times);
    if (times.empty())
        for (const auto &layer : title_->layers) collect_timeline_keyframes(layer, times);

    constexpr double kEpsilon = 1.0 / 240.0;
    double target = title_->duration + 1.0;
    for (double t : times) {
        if (t > playhead_ + kEpsilon)
            target = std::min(target, t);
    }
    if (target <= title_->duration) on_playhead_changed(target);
}



#ifdef _WIN32
/* winmm, declared here to keep <windows.h> out of the editor sources. */
extern "C" __declspec(dllimport) unsigned int __stdcall timeBeginPeriod(unsigned int);
extern "C" __declspec(dllimport) unsigned int __stdcall timeEndPeriod(unsigned int);
#pragma comment(lib, "winmm.lib")
#endif

/* Windows 11 applies timer resolution per process. Without a request of its
 * own the editor's timers advance in 15.6 ms steps, so a 40 ms frame tick
 * fired at 31 or 47 ms and 25 fps playback ran at about 22. Hold 1 ms while
 * the transport runs, as media players do, and release it once the transport
 * timer has stopped or the editor closes. */
void TitleEditor::hold_playback_timer_resolution(bool hold)
{
#ifdef _WIN32
    if (hold && !playback_timer_resolution_held_) {
        playback_timer_resolution_held_ = timeBeginPeriod(1) == 0;
    } else if (!hold && playback_timer_resolution_held_) {
        timeEndPeriod(1);
        playback_timer_resolution_held_ = false;
    }
    if (!hold || !playback_timer_resolution_held_)
        return;
    if (!playback_resolution_watchdog_) {
        playback_resolution_watchdog_ = new QTimer(this);
        playback_resolution_watchdog_->setSingleShot(true);
        playback_resolution_watchdog_->setInterval(500);
        connect(playback_resolution_watchdog_, &QTimer::timeout, this, [this]() {
            if (play_timer_ && play_timer_->isActive())
                playback_resolution_watchdog_->start();
            else
                hold_playback_timer_resolution(false);
        });
    }
    if (!playback_resolution_watchdog_->isActive())
        playback_resolution_watchdog_->start();
#else
    (void)hold;
#endif
}

void TitleEditor::reset_playback_timer_cadence()
{
    playback_timer_frame_duration_ms_ = 0.0;
    playback_cadence_clock_.invalidate();
    schedule_next_playback_timer_interval();
}

void TitleEditor::schedule_next_playback_timer_interval()
{
    if (!play_timer_)
        return;
    hold_playback_timer_resolution(true);
    const double exact_ms = std::max(
        1.0, editor_playback_ui_frame_duration() * 1000.0);
    /* setInterval() restarts the timer from now, so a relative interval
     * would add every tick's dispatch latency to the cadence (40 ms ticks
     * arriving every ~41-42 ms played 25 fps at ~24). Aim at absolute
     * deadlines instead; fractional rates such as 29.97 need no rounding
     * correction either. */
    if (!playback_cadence_clock_.isValid() ||
        std::abs(playback_timer_frame_duration_ms_ - exact_ms) > 1e-6) {
        playback_timer_frame_duration_ms_ = exact_ms;
        playback_cadence_clock_.start();
        playback_next_deadline_ms_ = 0.0;
    }
    const double now_ms = playback_cadence_clock_.nsecsElapsed() / 1.0e6;
    playback_next_deadline_ms_ += exact_ms;
    /* After a real stall, resume the cadence instead of firing a burst. */
    if (playback_next_deadline_ms_ < now_ms)
        playback_next_deadline_ms_ = now_ms + exact_ms;
    play_timer_->setInterval(std::max(1, static_cast<int>(
        std::lround(playback_next_deadline_ms_ - now_ms))));
}

void TitleEditor::tick()
{
    if (shutting_down_)
        return;
    if (!title_ || !playing_) return;
    /* Alternate floor/ceil millisecond intervals so fractional project rates
     * such as 59.94/60 and 29.97 do not become a permanently slower rounded
     * transport. Scheduling at the beginning of the tick also includes the
     * current processing time in the next deadline instead of adding it. */
    schedule_next_playback_timer_interval();
    const CachePlaybackSettings cache_settings = CacheManager::instance().playbackSettings();
    double dt = obs_frame_duration();
    if (!cache_settings.play_every_frame) {
        /* Nanosecond precision: restart() truncates to whole milliseconds. */
        dt = 0.0;
        if (playback_clock_.isValid()) {
            dt = playback_clock_.nsecsElapsed() / 1.0e9;
            playback_clock_.restart();
        }
        if (dt <= 0.0) dt = play_timer_->interval() / 1000.0;
        dt *= std::max(0.01, cache_settings.speed_percent / 100.0);
        if (cache_settings.skip_frames > 0)
            dt += obs_frame_duration() * cache_settings.skip_frames;
    } else {
        /* Play Every Frame is deterministic project-frame playback.  It must
         * never silently become wall-clock playback when the OBS/project FPS
         * is higher than the editor repaint cadence. */
        dt = std::max(0.000001, obs_frame_duration());
        if (playback_clock_.isValid())
            playback_clock_.restart();
    }

    double duration = std::max(0.001, title_->duration);
    double loop_start = std::clamp(title_->loop_start, 0.0, title_->duration);
    double loop_end = std::clamp(title_->loop_end, loop_start, title_->duration);
    double loop_len = std::max(0.001, loop_end - loop_start);
    double t = playhead_;
    bool stop_after_frame = false;
    bool loop_discontinuity = false;

    if (manual_reverse_playback_) {
        t = playhead_ - dt;
        if (t <= 0.0) {
            t = 0.0;
            stop_after_frame = true;
        }
        const double next_playhead = snap_to_obs_frame(t);
        if (cache_settings.cached_frames_only && canvas_ &&
            !canvas_->prepare_cached_playback_frame(next_playhead))
            return;
        if (stop_after_frame) {
            playing_ = false;
            if (canvas_) canvas_->set_playback_active(false);
            manual_reverse_playback_ = false;
            playback_reverse_ = false;
            play_timer_->stop();
            act_play_->setText("▶");
            act_play_->setIcon(obs_icon("play.svg"));
            sync_editor_audio_preview(false);
        }
        apply_playhead_change(next_playhead, true);
        return;
    }

    const bool follow_title_mode = cache_settings.follow_title_playback_mode;
    const bool preview_loop = (!follow_title_mode && cache_settings.mode == CachePlaybackMode::Loop) || full_loop_playback_;
    const bool preview_ping_pong = !follow_title_mode && cache_settings.mode == CachePlaybackMode::PingPong;
    const bool preview_play_once = !follow_title_mode && cache_settings.mode == CachePlaybackMode::PlayOnce;
    const bool authored_ping_pong = follow_title_mode && !full_loop_playback_ &&
        title_->playback_mode == 1 && title_->loop_type == 1;
    if (!preview_ping_pong && !authored_ping_pong)
        playback_reverse_ = false;
    if (preview_loop && !preview_ping_pong && full_loop_playback_) {
        const double unwrapped_time = playhead_ + dt;
        loop_discontinuity = unwrapped_time >= duration;
        t = std::fmod(unwrapped_time, duration);
    } else if (preview_ping_pong) {
        t += (playback_reverse_ ? -dt : dt);
        if (!playback_reverse_ && t >= duration) {
            t = duration - std::fmod(t - duration, duration);
            playback_reverse_ = true;
        } else if (playback_reverse_ && t <= 0.0) {
            t = std::fmod(-t, duration);
            playback_reverse_ = false;
        }
    } else if (preview_loop) {
        const double unwrapped_time = playhead_ + dt;
        loop_discontinuity = unwrapped_time >= duration;
        t = std::fmod(unwrapped_time, duration);
    } else if (preview_play_once) {
        t = playhead_ + dt;
        if (t >= title_->duration) {
            t = title_->duration;
            stop_after_frame = true;
        }
    } else {
        switch (title_->playback_mode) {
        case 1: /* Loop in/out between Loop Start and Loop End */
            if (loop_end <= loop_start + 0.0001) {
                const double unwrapped_time = playhead_ + dt;
                loop_discontinuity = unwrapped_time >= duration;
                t = std::fmod(unwrapped_time, duration);
            } else if (title_->loop_type == 1) {
                t += (playback_reverse_ ? -dt : dt);
                if (!playback_reverse_ && t >= loop_end) {
                    t = loop_end - std::fmod(t - loop_end, loop_len);
                    playback_reverse_ = true;
                } else if (playback_reverse_ && t <= loop_start) {
                    t = loop_start + std::fmod(loop_start - t, loop_len);
                    playback_reverse_ = false;
                }
            } else {
                t = playhead_ + dt;
                if (t >= loop_end) {
                    loop_discontinuity = true;
                    t = loop_start + std::fmod(t - loop_end, loop_len);
                }
            }
            break;
        case 2: { /* Pause at timeline position */
            double pause_time = std::clamp(title_->pause_time, 0.0, title_->duration);
            t = playhead_ + dt;
            const bool approaching_pause =
                playhead_ < pause_time - obs_frame_duration() * 0.5;
            if (approaching_pause && t >= pause_time) {
                t = pause_time;
                stop_after_frame = true;
            } else if (!approaching_pause && t >= title_->duration) {
                /* From Current Time can resume a held Pause title to preview
                 * its authored outro instead of stopping forever on the same
                 * pause frame. From Beginning still resets to zero first. */
                t = title_->duration;
                stop_after_frame = true;
            }
            break;
        }
        default: /* Play once */
            t = playhead_ + dt;
            if (t >= title_->duration) {
                t = title_->duration;
                stop_after_frame = true;
            }
            break;
        }
    }
    double next_playhead = snap_to_obs_frame(t);
    /* Skip Frames is wall-clock mastered: elapsed timeline time is the source
     * of truth and the renderer may drop visual frames to catch up. Audio is
     * corrected toward this playhead, never allowed to drive or jump it. */
    if (cache_settings.cached_frames_only && canvas_ &&
        !canvas_->prepare_cached_playback_frame(next_playhead)) {
        /* Play after rendering means the playhead must not outrun the cache.
         * Keep the current visible frame and let the realtime queue prepare the
         * exact next frame; the next timer tick will advance as soon as it is
         * available. */
        return;
    }
    if (stop_after_frame) {
        playing_ = false;
        if (canvas_) canvas_->set_playback_active(false);
        play_timer_->stop();
        act_play_->setText("▶");
        act_play_->setIcon(obs_icon("play.svg"));
        sync_editor_audio_preview(false);
    }
    apply_playhead_change(next_playhead, true);
    if (loop_discontinuity && playing_) {
        /* A restart loop jumps from the end boundary back to its start.  The
         * monitored audio clock is still reporting the pre-wrap time during
         * this tick, so it must neither override the wrapped playhead nor keep
         * an ended private media source pinned at the final frame.  Publish a
         * real discontinuity after the new playhead is installed; the audio
         * runtime then resets its sample cursor and OBS resumes the source at
         * the loop start. Ping-pong never enters this path because its time is
         * continuous and only its direction changes. */
        sync_editor_audio_preview(true);
    }
}

static bool editor_focus_accepts_text(QWidget *widget)
{
    return qobject_cast<QLineEdit *>(widget) ||
           qobject_cast<QTextEdit *>(widget) ||
           qobject_cast<QPlainTextEdit *>(widget) ||
           qobject_cast<QAbstractSpinBox *>(widget) ||
           qobject_cast<QComboBox *>(widget);
}

/* Whether the Undo/Redo keys belong to the focused field rather than to the
 * title. Text fields keep their own history. A number field has one only while
 * it holds typed text that is not its value yet, and a plain list never has. */
static bool editor_field_owns_undo(QWidget *widget)
{
    if (auto *spin = qobject_cast<QDoubleSpinBox *>(widget)) {
        if (spin->cleanText() == spin->textFromValue(spin->value()))
            return false;
        return std::abs(spin->valueFromText(spin->text()) - spin->value()) >
            0.5 * std::pow(10.0, -spin->decimals());
    }
    if (auto *spin = qobject_cast<QSpinBox *>(widget)) {
        if (!spin->specialValueText().isEmpty() &&
            spin->text() == spin->specialValueText())
            return false;
        bool number = false;
        const int typed = spin->locale().toInt(spin->cleanText(), &number);
        return !number || typed != spin->value();
    }
    if (auto *combo = qobject_cast<QComboBox *>(widget))
        return combo->isEditable();
    return editor_focus_accepts_text(widget);
}

void TitleEditor::show_about()
{
    QDialog dialog(this);
    fxm_apply_brand_icon(&dialog);
    dialog.setWindowTitle(fxm_tr("OBSTitles.AboutTitle"));
    dialog.setModal(true);
    dialog.setWindowFlags(dialog.windowFlags() | Qt::FramelessWindowHint);
    dialog.setAttribute(Qt::WA_TranslucentBackground);
    dialog.setFixedSize(flux::brand::kCardSize);

    auto *layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(new flux::brand::AboutWidget(fxm_brand_card_spec(), &dialog));

    dialog.exec();
}

void TitleEditor::show_preferences()
{
    show_preferences_dialog(this, this);
}

void TitleEditor::show_global_preferences(QWidget *parent)
{
    show_preferences_dialog(parent, nullptr);
}

static bool fxm_reset_remove_directory(const QString &path)
{
    const QString clean = QDir::cleanPath(path.trimmed());
    if (clean.isEmpty())
        return true;

    const QFileInfo info(clean);
    const QString absolute = info.absoluteFilePath();
    const QString home = QDir::cleanPath(QDir::homePath());
    const QString app_data = QDir::cleanPath(
        QStandardPaths::writableLocation(QStandardPaths::AppDataLocation));
    const QString cache = QDir::cleanPath(
        QStandardPaths::writableLocation(QStandardPaths::CacheLocation));
    if (QDir(absolute).isRoot() || absolute == home || absolute == app_data || absolute == cache)
        return false;

    QDir directory(absolute);
    return !directory.exists() || directory.removeRecursively();
}

static bool fxm_reset_remove_logs(const QString &path)
{
    QDir directory(path);
    if (!directory.exists())
        return true;

    bool removed = true;
    const QStringList filters = {
        QStringLiteral("flux-motion*.log"),
        QStringLiteral("flux_motion*.log"),
        QStringLiteral("*.fxm.log")
    };
    for (const QString &file : directory.entryList(filters, QDir::Files))
        removed = directory.remove(file) && removed;
    return removed;
}

static QStringList fxm_reset_all_user_data()
{
    QStringList failures;
    const QString disk_cache = CacheManager::instance().diskCacheLocation();
    const QString log_directory = TitlePreferences::logging_directory();

    CacheManager::instance().clearAll();

    const QStringList applications = {
        QStringLiteral("Dock"),
        QStringLiteral("Color"),
        QStringLiteral("EditorPanels")
    };
    for (const QString &application : applications) {
        for (QSettings::Format format : {QSettings::NativeFormat, QSettings::IniFormat}) {
            QSettings settings(format, QSettings::UserScope,
                               QStringLiteral("FluxMotion"), application);
            const QString settings_file = settings.fileName();
            settings.clear();
            settings.sync();
            if (settings.status() != QSettings::NoError)
                failures << settings_file;
            if (format == QSettings::IniFormat && QFileInfo::exists(settings_file) &&
                !QFile::remove(settings_file))
                failures << settings_file;
        }
    }

#if defined(Q_OS_WIN)
    // QSettings uses this registry subtree on Windows. Clearing the root also
    // removes orphaned keys left by older application identifiers.
    QSettings registry(QStringLiteral("HKEY_CURRENT_USER\\Software\\FluxMotion"),
                       QSettings::NativeFormat);
    registry.clear();
    registry.sync();
    if (registry.status() != QSettings::NoError)
        failures << QStringLiteral("HKEY_CURRENT_USER\\Software\\FluxMotion");
#endif

    QString module_config;
    if (auto *provider = fxm::host_context_provider())
        module_config = QString::fromStdString(provider->config_path(""));

    const QString app_data = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    const QString cache_root = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    QStringList directories = {
        module_config,
        disk_cache,
        QDir(app_data).filePath(QStringLiteral("style-presets")),
        QDir(app_data).filePath(QStringLiteral("palettes")),
        QDir(app_data).filePath(QStringLiteral("Effects")),
        QDir(app_data).filePath(QStringLiteral("logs")),
        QDir(cache_root).filePath(QStringLiteral("frame-cache")),
        QDir(cache_root).filePath(QStringLiteral("video-proxies")),
        QDir(cache_root).filePath(QStringLiteral("video-optical-flow"))
    };
    directories.removeDuplicates();
    for (const QString &directory : directories) {
        if (!directory.trimmed().isEmpty() && !fxm_reset_remove_directory(directory))
            failures << directory;
    }

    // A custom log location may be a shared folder, so remove only FXM logs
    // instead of recursively deleting the user-selected directory.
    if (!fxm_reset_remove_logs(log_directory))
        failures << log_directory;

    failures.removeDuplicates();
    return failures;
}

/* A row of choices, one picked, as in Flux Broadcaster's settings. An id of -1
 * has none picked. */
static QButtonGroup *fxm_choice_row(QWidget *parent, QBoxLayout *into,
                                    const std::vector<std::pair<int, QString>> &choices, int current)
{
    auto *row = new QHBoxLayout();
    row->setSpacing(4);
    auto *group = new QButtonGroup(parent);
    group->setExclusive(true);
    for (const auto &[id, label] : choices) {
        auto *choice = new QPushButton(label, parent);
        choice->setCheckable(true);
        choice->setAutoDefault(false);
        choice->setCursor(Qt::PointingHandCursor);
        choice->setProperty("fluxRole", QStringLiteral("choice"));
        choice->setChecked(id == current);
        group->addButton(choice, id);
        row->addWidget(choice);
    }
    row->addStretch(1);
    into->addLayout(row);
    return group;
}

void TitleEditor::show_preferences_dialog(QWidget *parent, TitleEditor *editor)
{
    using flux::workspace::SettingsWindow;
    auto *dialog = new SettingsWindow(fxm_tr("OBSTitles.Settings"), fxm_tr("OBSTitles.Close"), parent);
    fxm_apply_brand_icon(dialog);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(fxm_tr("OBSTitles.PreferencesWindowTitle"));

    const QPalette pal = dialog->palette();
    const QColor border = pal.color(QPalette::Mid);
    const QColor highlight = pal.color(QPalette::Highlight);
    /* A path and the button that looks for it. */
    const auto path_row = [dialog](QLineEdit *path, QPushButton *browse) {
        auto *row = new QWidget(dialog);
        auto *layout = new QHBoxLayout(row);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(8);
        layout->addWidget(path, 1);
        layout->addWidget(browse);
        return row;
    };

    auto *editor_page_layout = dialog->addPage(
        fxm_icon("edit.svg"), fxm_tr("OBSTitles.EditorPreferences"), fxm_tr("OBSTitles.SettingsAboutEditor"));
    auto *editor_page = editor_page_layout->parentWidget();
    SettingsWindow::add_heading(editor_page_layout, fxm_tr("OBSTitles.Autosave"));
    auto *autosave_enabled = new FxmSwitch(fxm_tr("OBSTitles.EnableAutosave"), editor_page);
    autosave_enabled->setChecked(TitlePreferences::autosave_enabled());
    autosave_enabled->setToolTip(fxm_tr("OBSTitles.EnableAutosaveTooltip"));
    auto *autosave_interval = new QSpinBox(editor_page);
    autosave_interval->setRange(1, 60);
    autosave_interval->setSuffix(fxm_tr("OBSTitles.MinutesSuffix"));
    autosave_interval->setValue(TitlePreferences::autosave_interval_minutes());
    autosave_interval->setEnabled(autosave_enabled->isChecked());
    autosave_interval->setToolTip(fxm_tr("OBSTitles.AutosaveIntervalTooltip"));
    SettingsWindow::add_switch(editor_page_layout, autosave_enabled, fxm_tr("OBSTitles.AutosaveHint"));
    SettingsWindow::add_field(editor_page_layout, fxm_tr("OBSTitles.AutosaveInterval"), autosave_interval, QString(), 120);

    SettingsWindow::add_heading(editor_page_layout, fxm_tr("OBSTitles.PreviewAudio"));
    auto *preview_audio_device = new QComboBox(editor_page);
    preview_audio_device->addItem(
        fxm_tr("OBSTitles.SystemDefaultAudioDevice"), QString());
    if (auto *host = fxm::editor_host::editor_host()) {
        for (const auto &device : host->audio_output_devices()) {
            QString label = QString::fromStdString(device.description);
            if (device.is_default)
                label += fxm_tr("OBSTitles.DefaultAudioDeviceSuffix");
            preview_audio_device->addItem(
                label, QString::fromStdString(device.id));
        }
    }
    const int selected_audio_device = preview_audio_device->findData(
        TitlePreferences::preview_audio_device_id());
    preview_audio_device->setCurrentIndex(
        selected_audio_device >= 0 ? selected_audio_device : 0);
    preview_audio_device->setToolTip(
        fxm_tr("OBSTitles.PreviewAudioDeviceTooltip"));
    SettingsWindow::add_field(editor_page_layout, fxm_tr("OBSTitles.AudioOutputDevice"), preview_audio_device, QString(), 300);

    SettingsWindow::add_heading(editor_page_layout, fxm_tr("OBSTitles.FluxEncoderPreferences"));
    auto *flux_encoder_executable = new QLineEdit(
        fxm::encoder::FluxEncoderClient::configuredExecutablePath(),
        editor_page);
    flux_encoder_executable->setPlaceholderText(
        fxm_tr("OBSTitles.FluxEncoderExecutablePlaceholder"));
    flux_encoder_executable->setToolTip(
        fxm_tr("OBSTitles.FluxEncoderExecutableTooltip"));
    auto *browse_flux_encoder = new QPushButton(
        fxm_tr("OBSTitles.Browse"), editor_page);
    SettingsWindow::add_wide(editor_page_layout, fxm_tr("OBSTitles.FluxEncoderExecutable"),
                             path_row(flux_encoder_executable, browse_flux_encoder),
                             fxm_tr("OBSTitles.FluxEncoderExecutableHint"));
    editor_page_layout->addStretch(1);

    const auto apply_flux_encoder_override =
        [flux_encoder_executable, editor]() {
            fxm::encoder::FluxEncoderClient::setConfiguredExecutablePath(
                flux_encoder_executable->text());
            flux_encoder_executable->setText(
                fxm::encoder::FluxEncoderClient::configuredExecutablePath());
            if (editor)
                editor->refresh_flux_encoder_export_action();
        };
    connect(flux_encoder_executable, &QLineEdit::editingFinished,
            dialog, apply_flux_encoder_override);
    connect(browse_flux_encoder, &QPushButton::clicked, dialog,
            [dialog, flux_encoder_executable,
             apply_flux_encoder_override]() {
        const QString configured = flux_encoder_executable->text().trimmed();
        const QString start_path = configured.isEmpty()
            ? QDir::homePath() : configured;
#if defined(Q_OS_WIN)
        const QString filter = fxm_tr(
            "OBSTitles.WindowsExecutableFilesFilter");
#else
        const QString filter = fxm_tr("OBSTitles.AllFiles");
#endif
        const QString path = QFileDialog::getOpenFileName(
            dialog, fxm_tr("OBSTitles.ChooseFluxEncoderExecutable"),
            start_path, filter);
        if (path.isEmpty())
            return;
        flux_encoder_executable->setText(QDir::toNativeSeparators(path));
        apply_flux_encoder_override();
    });

    auto *colors_layout = dialog->addPage(
        fxm_icon("layer-type-color-solid.svg"), fxm_tr("OBSTitles.Appearance"), fxm_tr("OBSTitles.SettingsAboutAppearance"));
    auto *colors_page = colors_layout->parentWidget();
    auto *editor_theme = new QComboBox(colors_page);
    editor_theme->addItem(fxm_tr("OBSTitles.EditorThemeFluxMotion"),
                          fxm::editor::editor_theme_id(fxm::editor::EditorTheme::FluxMotion));
    const int current_theme_index = editor_theme->findData(
        fxm::editor::editor_theme_id(fxm::editor::current_editor_theme()));
    editor_theme->setCurrentIndex(current_theme_index >= 0 ? current_theme_index : 0);
    SettingsWindow::add_field(colors_layout, fxm_tr("OBSTitles.EditorTheme"), editor_theme);

    auto update_appearance = [editor]() {
        if (!editor) {
            TitlePreferences::notify_changed(nullptr);
            return;
        }
        if (editor->layers_)
            editor->layers_->refresh();
        if (editor->timeline_)
            editor->timeline_->update();
        if (editor->canvas_)
            editor->canvas_->update();
    };

    auto color_to_text = [](const QColor &color) {
        return color.alpha() < 255 ? color.name(QColor::HexArgb).toUpper()
                                   : color.name(QColor::HexRgb).toUpper();
    };
    auto apply_color_button = [border, highlight, color_to_text](QPushButton *button, const QColor &color) {
        const QColor label_color = color.lightness() < 128 ? Qt::white : Qt::black;
        button->setText(color_to_text(color));
        button->setStyleSheet(QStringLiteral(
            "QPushButton{color:%1;background:%2;border:1px solid %3;border-radius:4px;padding:4px 8px;text-align:left;font-weight:400;}"
            "QPushButton:hover{border-color:%4;}")
            .arg(label_color.name(QColor::HexRgb),
                 color.name(QColor::HexArgb),
                 border.name(QColor::HexRgb),
                 highlight.name(QColor::HexRgb)));
    };
    auto add_color_button_row = [&](const QString &label, std::function<QColor()> current_color,
                                    std::function<void(const QColor &)> apply_color) {
        auto *button = new QPushButton(colors_page);
        button->setAutoDefault(false);
        button->setCursor(Qt::PointingHandCursor);
        apply_color_button(button, current_color());
        SettingsWindow::add_field(colors_layout, label, button, QString(), 120);
        connect(button, &QPushButton::clicked, dialog, [dialog, button, label, apply_color_button, apply_color, current_color]() mutable {
            auto *picker = new color_widgets::ColorDialog(dialog);
            picker->setAttribute(Qt::WA_DeleteOnClose);
            picker->setWindowTitle(label);
            picker->setAlphaEnabled(true);
            picker->setButtonMode(color_widgets::ColorDialog::OkApplyCancel);
            picker->setColor(current_color());
            fxm_apply_color_dialog_theme(picker);
            connect(picker, &color_widgets::ColorDialog::colorChanged, dialog, [button, apply_color_button, apply_color](const QColor &color) mutable {
                if (!color.isValid())
                    return;
                apply_color(color);
                apply_color_button(button, color);
            });
            picker->open();
        });
    };
    auto add_timeline_color_row = [&](const QString &label, TitlePreferences::TimelineColorRole role) {
        add_color_button_row(label, [role]() { return TitlePreferences::timeline_color(role); }, [role, update_appearance](const QColor &color) {
            TitlePreferences::set_timeline_color(role, color);
            update_appearance();
        });
    };

    SettingsWindow::add_heading(colors_layout, fxm_tr("OBSTitles.Timeline"));
    add_timeline_color_row(fxm_tr("OBSTitles.TextLayers"), TitlePreferences::TimelineColorRole::TextLayer);
    add_timeline_color_row(fxm_tr("OBSTitles.ClockLayers"), TitlePreferences::TimelineColorRole::ClockLayer);
    add_timeline_color_row(fxm_tr("OBSTitles.TickerLayers"), TitlePreferences::TimelineColorRole::TickerLayer);
    add_timeline_color_row(fxm_tr("OBSTitles.ObjectLayers"), TitlePreferences::TimelineColorRole::ObjectLayer);
    add_timeline_color_row(fxm_tr("OBSTitles.ImageLayers"), TitlePreferences::TimelineColorRole::ImageLayer);
    add_timeline_color_row(fxm_tr("OBSTitles.VideoLayers"), TitlePreferences::TimelineColorRole::VideoLayer);
    add_timeline_color_row(fxm_tr("OBSTitles.AudioLayers"), TitlePreferences::TimelineColorRole::AudioLayer);
    add_timeline_color_row(fxm_tr("OBSTitles.EmptyLayers"), TitlePreferences::TimelineColorRole::EmptyLayer);
    add_timeline_color_row(fxm_tr("OBSTitles.AdjustmentLayers"), TitlePreferences::TimelineColorRole::AdjustmentLayer);
    add_timeline_color_row(fxm_tr("OBSTitles.ColorSolidLayers"), TitlePreferences::TimelineColorRole::ColorSolidLayer);
    add_timeline_color_row(fxm_tr("OBSTitles.CameraLayers"), TitlePreferences::TimelineColorRole::CameraLayer);
    add_timeline_color_row(fxm_tr("OBSTitles.LightLayers"), TitlePreferences::TimelineColorRole::LightLayer);
    add_timeline_color_row(fxm_tr("OBSTitles.GroupLayers"), TitlePreferences::TimelineColorRole::GroupLayer);
    add_timeline_color_row(fxm_tr("OBSTitles.CurrentTime"), TitlePreferences::TimelineColorRole::Current);
    add_timeline_color_row(fxm_tr("OBSTitles.PauseMarker"), TitlePreferences::TimelineColorRole::Pause);
    add_timeline_color_row(fxm_tr("OBSTitles.LoopStartEnd"), TitlePreferences::TimelineColorRole::Loop);

    auto add_canvas_color_row = [&](const QString &label, TitlePreferences::CanvasHelperColorRole role) {
        add_color_button_row(label, [role]() { return TitlePreferences::canvas_helper_color(role); }, [role, update_appearance](const QColor &color) {
            TitlePreferences::set_canvas_helper_color(role, color);
            update_appearance();
        });
    };
    SettingsWindow::add_heading(colors_layout, fxm_tr("OBSTitles.Canvas"));
    add_canvas_color_row(fxm_tr("OBSTitles.CanvasGuidelines"), TitlePreferences::CanvasHelperColorRole::Guides);
    add_canvas_color_row(fxm_tr("OBSTitles.ActiveGuidelines"), TitlePreferences::CanvasHelperColorRole::ActiveGuide);
    add_canvas_color_row(fxm_tr("OBSTitles.RulerMouseIndicators"), TitlePreferences::CanvasHelperColorRole::RulerMouseIndicator);
    add_canvas_color_row(fxm_tr("OBSTitles.HoverBoundingBoxes"), TitlePreferences::CanvasHelperColorRole::HoverBoundingBox);
    add_canvas_color_row(fxm_tr("OBSTitles.SelectionBoundingBoxes"), TitlePreferences::CanvasHelperColorRole::SelectionBoundingBox);
    add_canvas_color_row(fxm_tr("OBSTitles.TextBoundingBoxes"), TitlePreferences::CanvasHelperColorRole::TextBoundingBox);
    add_canvas_color_row(fxm_tr("OBSTitles.CanvasSnapLines"), TitlePreferences::CanvasHelperColorRole::CanvasSnapLines);
    add_canvas_color_row(fxm_tr("OBSTitles.ObjectSnapLines"), TitlePreferences::CanvasHelperColorRole::ObjectSnapLines);
    add_canvas_color_row(fxm_tr("OBSTitles.CanvasBorder"), TitlePreferences::CanvasHelperColorRole::CanvasBorder);
    add_canvas_color_row(fxm_tr("OBSTitles.ActionSafeGuides"), TitlePreferences::CanvasHelperColorRole::ActionSafe);
    add_canvas_color_row(fxm_tr("OBSTitles.GraphicsSafeGuides"), TitlePreferences::CanvasHelperColorRole::GraphicsSafe);
    add_color_button_row(fxm_tr("OBSTitles.SceneMaskObjects"), []() { return TitlePreferences::scene_mask_color(); }, [update_appearance](const QColor &color) {
        TitlePreferences::set_scene_mask_color(color);
        update_appearance();
    });
    colors_layout->addStretch(1);

    auto *three_d_layout = dialog->addPage(
        fxm_icon("layer-type-object3d.svg"), QStringLiteral("3D"), fxm_tr("OBSTitles.SettingsAbout3D"));
    auto *three_d_page = three_d_layout->parentWidget();
    /* First what Flux Broadcaster's Settings, 3D has too: the same settings, in
     * the same order and words. The parts under it are Flux Motion's own. */
    SettingsWindow::add_heading(three_d_layout, fxm_tr("OBSTitles.RayTracingGroup"));
    auto *ray_tracing = new FxmSwitch(fxm_tr("OBSTitles.RayTracing"), three_d_page);
    ray_tracing->setChecked(TitlePreferences::ray_tracing_enabled());
    SettingsWindow::add_switch(three_d_layout, ray_tracing, fxm_tr("OBSTitles.RayTracingHint"));
    const bool can_reconstruct = title_source_ray_reconstruction_installed();
    auto *ray_reconstruction = new FxmSwitch(fxm_tr("OBSTitles.RayReconstruction"), three_d_page);
    ray_reconstruction->setEnabled(can_reconstruct);
    ray_reconstruction->setChecked(can_reconstruct && TitlePreferences::ray_reconstruction_enabled());
    SettingsWindow::add_switch(three_d_layout, ray_reconstruction,
                               can_reconstruct ? fxm_tr("OBSTitles.RayReconstructionHint")
                                               : fxm_tr("OBSTitles.RayReconstructionMissing"));
    three_d_layout->addWidget(new QLabel(fxm_tr("OBSTitles.RayUpscaler"), three_d_page));
    auto *ray_upscaler = fxm_choice_row(three_d_page, three_d_layout,
                                        {{0, fxm_tr("OBSTitles.RayUpscalerOff")},
                                         {1, fxm_tr("OBSTitles.RayUpscalerDlss")},
                                         {2, fxm_tr("OBSTitles.RayUpscalerFsr")}},
                                        TitlePreferences::ray_upscaler());
    QString upscaler_hint = fxm_tr("OBSTitles.RayUpscalerHint");
    for (const int upscaler : {1, 2}) {
        if (title_source_upscaler_installed(upscaler))
            continue;
        ray_upscaler->button(upscaler)->setEnabled(false);
        upscaler_hint += QLatin1Char(' ') + fxm_tr(upscaler == 1 ? "OBSTitles.RayUpscalerDlssMissing"
                                                                 : "OBSTitles.RayUpscalerFsrMissing");
    }
    SettingsWindow::add_hint(three_d_layout, upscaler_hint);
    three_d_layout->addWidget(new QLabel(fxm_tr("OBSTitles.RayUpscaleQualityLabel"), three_d_page));
    auto *ray_upscale_quality = fxm_choice_row(three_d_page, three_d_layout,
                                               {{0, fxm_tr("OBSTitles.RayUpscaleFull")},
                                                {1, fxm_tr("OBSTitles.RayUpscaleQuality")},
                                                {2, fxm_tr("OBSTitles.RayUpscaleBalanced")},
                                                {3, fxm_tr("OBSTitles.RayUpscalePerformance")},
                                                {4, fxm_tr("OBSTitles.RayUpscaleUltra")}},
                                               TitlePreferences::ray_upscale_quality());
    auto *ray_quality_hint = SettingsWindow::add_hint(three_d_layout, QString());
    /* What goes together, as in Flux Broadcaster. */
    const auto sync_ray = [=]() {
        static const char *const sizes[] = {"1920 × 1080", "1280 × 720", "1129 × 635", "960 × 540", "640 × 360"};
        const bool traced = TitlePreferences::ray_tracing_enabled();
        ray_reconstruction->setEnabled(traced && can_reconstruct);
        for (QAbstractButton *choice : ray_upscaler->buttons()) {
            const int id = ray_upscaler->id(choice);
            choice->setEnabled(traced && (id == 0 || title_source_upscaler_installed(id)));
        }
        for (QAbstractButton *choice : ray_upscale_quality->buttons())
            choice->setEnabled(traced && TitlePreferences::ray_upscaler() != 0);
        QString hint = fxm_tr("OBSTitles.RayUpscaleSize").arg(QString::fromUtf8(sizes[TitlePreferences::ray_upscale_quality()]));
        if (can_reconstruct && TitlePreferences::ray_reconstruction_enabled())
            hint += QLatin1Char(' ') + fxm_tr("OBSTitles.RayUpscaleReconstruction");
        ray_quality_hint->setText(hint);
    };
    sync_ray();

    SettingsWindow::add_heading(three_d_layout, fxm_tr("OBSTitles.Quality"));
    auto *shadow_map_size = new QComboBox(three_d_page);
    for (int size : {256, 512, 1024, 2048, 4096})
        shadow_map_size->addItem(fxm_tr("OBSTitles.Px2").arg(size), size);
    const int shadow_map_index = shadow_map_size->findData(
        TitlePreferences::shadow_map_size_px());
    shadow_map_size->setCurrentIndex(shadow_map_index >= 0 ? shadow_map_index : 3);
    shadow_map_size->setToolTip(QStringLiteral(
        "Resolution used for 3D shadow maps. Higher values improve shadow detail but use more GPU memory and time. The selected value is saved permanently for future sessions."));
    SettingsWindow::add_field(three_d_layout, fxm_tr("OBSTitles.ShadowmapSize"), shadow_map_size);

    auto *antialiasing_3d = new QComboBox(three_d_page);
    antialiasing_3d->addItem(fxm_tr("OBSTitles.Off"), 1);
    antialiasing_3d->addItem(fxm_tr("OBSTitles.x2SupersamplingDefault"), 2);
    antialiasing_3d->addItem(fxm_tr("OBSTitles.x3Supersampling"), 3);
    antialiasing_3d->addItem(fxm_tr("OBSTitles.x4Supersampling"), 4);
    antialiasing_3d->setCurrentIndex(std::max(0, antialiasing_3d->findData(
        TitlePreferences::depth_supersample_factor())));
    antialiasing_3d->setToolTip(QStringLiteral(
        "Antialiasing of 3D layers. 3x3 and 4x4 draw 9 and 16 samples per pixel "
        "and need far more GPU time and memory than 2x2."));
    SettingsWindow::add_field(three_d_layout, fxm_tr("OBSTitles.Antialiasing"), antialiasing_3d);

    auto *mesh_simplification = new QComboBox(three_d_page);
    mesh_simplification->addItem(fxm_tr("OBSTitles.OffFullDetail"), 0);
    mesh_simplification->addItem(fxm_tr("OBSTitles.BalancedDefault"), 1);
    mesh_simplification->addItem(fxm_tr("OBSTitles.Strong"), 2);
    mesh_simplification->setCurrentIndex(std::max(0, mesh_simplification->findData(
        TitlePreferences::mesh_simplification_level())));
    mesh_simplification->setToolTip(QStringLiteral(
        "Polygon count of extruded and bevelled 3D shapes, text and charts. "
        "Balanced merges flat and evenly sloped areas into larger polygons "
        "without changing the shape. Strong also samples corners and curves "
        "more coarsely; the difference is only visible up close at bevel "
        "corners."));
    SettingsWindow::add_field(three_d_layout, fxm_tr("OBSTitles.MeshSimplification"), mesh_simplification);

    SettingsWindow::add_heading(three_d_layout, fxm_tr("OBSTitles.AmbientOcclusion"));
    auto *occlusion_enabled = new FxmSwitch(fxm_tr("OBSTitles.AmbientOcclusion"), three_d_page);
    occlusion_enabled->setChecked(TitlePreferences::ambient_occlusion_enabled());
    occlusion_enabled->setToolTip(QStringLiteral(
        "Darkens creases and the contact areas between 3D layers."));
    SettingsWindow::add_switch(three_d_layout, occlusion_enabled);
    auto *occlusion_intensity = new QSpinBox(three_d_page);
    occlusion_intensity->setRange(0, 200);
    occlusion_intensity->setSuffix(QStringLiteral(" %"));
    occlusion_intensity->setValue(TitlePreferences::ambient_occlusion_intensity_percent());
    SettingsWindow::add_field(three_d_layout, fxm_tr("OBSTitles.OcclusionIntensity"), occlusion_intensity, QString(), 120);
    auto *occlusion_radius = new QSpinBox(three_d_page);
    occlusion_radius->setRange(4, 400);
    occlusion_radius->setSuffix(QStringLiteral(" px"));
    occlusion_radius->setValue(TitlePreferences::ambient_occlusion_radius_px());
    occlusion_radius->setToolTip(QStringLiteral(
        "Distance within which surfaces occlude each other."));
    SettingsWindow::add_field(three_d_layout, fxm_tr("OBSTitles.OcclusionRadius"), occlusion_radius, QString(), 120);

    SettingsWindow::add_heading(three_d_layout, fxm_tr("OBSTitles.Reflections"));
    auto *planar_reflections = new FxmSwitch(
        fxm_tr("OBSTitles.PlanarReflections"), three_d_page);
    planar_reflections->setChecked(
        TitlePreferences::planar_reflections_enabled());
    planar_reflections->setToolTip(QStringLiteral(
        "Exact mirroring on one flat layer. Turn on Planar Reflector in that "
        "layer's Material Options and give it a Reflection amount."));
    SettingsWindow::add_switch(three_d_layout, planar_reflections);
    auto *screen_space_reflections = new FxmSwitch(
        fxm_tr("OBSTitles.ScreenSpaceReflections"), three_d_page);
    screen_space_reflections->setChecked(
        TitlePreferences::screen_space_reflections_enabled());
    screen_space_reflections->setToolTip(QStringLiteral(
        "Reflections on every layer with a Reflection amount, including "
        "extruded sides. Only what the camera sees can be reflected."));
    SettingsWindow::add_switch(three_d_layout, screen_space_reflections);
    SettingsWindow::add_hint(three_d_layout, QStringLiteral(
        "Layers reflect according to the Metallic and Roughness values of "
        "their Material Options. Both need extra GPU time."));
    three_d_layout->addStretch(1);

    auto *advanced_layout = dialog->addPage(
        fxm_icon("settings.svg"), fxm_tr("OBSTitles.Advanced"), fxm_tr("OBSTitles.SettingsAboutAdvanced"));
    auto *advanced_page = advanced_layout->parentWidget();
    SettingsWindow::add_heading(advanced_layout, fxm_tr("OBSTitles.CachePrerendering"));
    auto *cache_enabled = new FxmSwitch(fxm_tr("OBSTitles.EnableCachingPrerender"), advanced_page);
    cache_enabled->setChecked(CacheManager::instance().cacheEnabled());
    cache_enabled->setToolTip(fxm_tr("OBSTitles.EnableCachingPrerenderTooltip"));
    SettingsWindow::add_switch(advanced_layout, cache_enabled);
    auto *ram_limit = new QSpinBox(advanced_page);
    const int maximum_ram_cache_mb = fxm::system_memory::maximum_cache_ram_mb();
    ram_limit->setRange(fxm::system_memory::kMinimumCacheRamMb, maximum_ram_cache_mb);
    ram_limit->setSingleStep(maximum_ram_cache_mb >= 2048 ? 128 : 16);
    ram_limit->setSuffix(QStringLiteral(" MB"));
    ram_limit->setValue(TitlePreferences::cache_ram_limit_mb());
    ram_limit->setToolTip(fxm_tr("OBSTitles.RamCacheLimitTooltip")
        .arg(maximum_ram_cache_mb));
    SettingsWindow::add_field(advanced_layout, fxm_tr("OBSTitles.RamCacheLimit"), ram_limit, QString(), 120);

    auto *disk_path = new QLineEdit(CacheManager::instance().diskCacheLocation(), advanced_page);
    auto *browse_cache = new QPushButton(fxm_tr("OBSTitles.Browse"), advanced_page);
    SettingsWindow::add_wide(advanced_layout, fxm_tr("OBSTitles.DiskCacheFolder"), path_row(disk_path, browse_cache));

    auto *cache_usage = new QLabel(advanced_page);
    cache_usage->setProperty("fluxRole", QStringLiteral("hint"));
    cache_usage->setWordWrap(true);
    auto *clear_cache_now = new QPushButton(fxm_tr("OBSTitles.ClearCacheNow"), advanced_page);
    clear_cache_now->setAutoDefault(false);
    clear_cache_now->setToolTip(fxm_tr("OBSTitles.ClearCacheNowTooltip"));
    auto *cache_row = new QHBoxLayout;
    cache_row->addWidget(cache_usage, 1);
    cache_row->addWidget(clear_cache_now, 0, Qt::AlignTop);
    advanced_layout->addLayout(cache_row);

    auto *clear_cache_on_exit = new FxmSwitch(fxm_tr("OBSTitles.ClearCacheOnExit"), advanced_page);
    clear_cache_on_exit->setChecked(TitlePreferences::clear_cache_on_exit());
    clear_cache_on_exit->setToolTip(fxm_tr("OBSTitles.ClearCacheOnExitTooltip"));
    SettingsWindow::add_switch(advanced_layout, clear_cache_on_exit);

    SettingsWindow::add_heading(advanced_layout, fxm_tr("OBSTitles.ResetFluxMotion"));
    SettingsWindow::add_hint(advanced_layout, fxm_tr("OBSTitles.PermanentlyDeleteAllSettingsRegistryEntriesAnd"));
    auto *reset_all_settings = new QPushButton(
        fxm_tr("OBSTitles.ResetAllFluxMotionSettings"), advanced_page);
    reset_all_settings->setObjectName(QStringLiteral("FxmDangerResetButton"));
    reset_all_settings->setProperty("fluxRole", QStringLiteral("danger"));
    reset_all_settings->setAutoDefault(false);
    advanced_layout->addWidget(reset_all_settings, 0, Qt::AlignLeft);
    advanced_layout->addStretch(1);

    auto *logging_layout = dialog->addPage(
        fxm_icon("list-view.svg"), fxm_tr("OBSTitles.Logging"), fxm_tr("OBSTitles.PluginEditorRenderingCacheAndMediaLogs"));
    auto *logging_page = logging_layout->parentWidget();
    auto *logging_enabled = new FxmSwitch(fxm_tr("OBSTitles.EnableFileLogging"), logging_page);
    logging_enabled->setChecked(TitlePreferences::logging_enabled());
    logging_enabled->setToolTip(fxm_tr("OBSTitles.FileLoggingTooltip"));
    SettingsWindow::add_switch(logging_layout, logging_enabled);
    auto *logging_level = new QComboBox(logging_page);
    logging_level->addItem(fxm_tr("OBSTitles.Off"), 0);
    logging_level->addItem(fxm_tr("OBSTitles.Error"), 1);
    logging_level->addItem(fxm_tr("OBSTitles.Warning"), 2);
    logging_level->addItem(fxm_tr("OBSTitles.Info"), 3);
    logging_level->addItem(fxm_tr("OBSTitles.Debug"), 4);
    logging_level->addItem(fxm_tr("OBSTitles.Trace"), 5);
    const int logging_level_index = logging_level->findData(TitlePreferences::logging_level());
    logging_level->setCurrentIndex(logging_level_index >= 0 ? logging_level_index : 3);
    SettingsWindow::add_field(logging_layout, fxm_tr("OBSTitles.Level"), logging_level);

    auto *logging_path = new QLineEdit(TitlePreferences::logging_directory(), logging_page);
    auto *browse_log = new QPushButton(fxm_tr("OBSTitles.Browse"), logging_page);
    SettingsWindow::add_wide(logging_layout, fxm_tr("OBSTitles.LogFolder"), path_row(logging_path, browse_log));

    auto *current_session_log = new QLabel(TitleLogger::currentSessionFilePath(), logging_page);
    current_session_log->setProperty("fluxRole", QStringLiteral("hint"));
    current_session_log->setTextInteractionFlags(Qt::TextSelectableByMouse);
    current_session_log->setWordWrap(true);
    SettingsWindow::add_wide(logging_layout, fxm_tr("OBSTitles.CurrentSessionLog"), current_session_log);
    auto *open_log_folder = new QPushButton(fxm_tr("OBSTitles.OpenFolder"), logging_page);
    auto *clear_log = new QPushButton(fxm_tr("OBSTitles.ClearLog"), logging_page);
    auto *log_actions = new QHBoxLayout;
    log_actions->addWidget(open_log_folder);
    log_actions->addWidget(clear_log);
    log_actions->addStretch(1);
    logging_layout->addLayout(log_actions);
    auto *mirror_obs = new FxmSwitch(fxm_tr("OBSTitles.AlsoWriteObsLog"), logging_page);
    mirror_obs->setChecked(TitlePreferences::logging_mirror_to_obs());
    SettingsWindow::add_switch(logging_layout, mirror_obs);

    SettingsWindow::add_heading(logging_layout, fxm_tr("OBSTitles.LoggingCategories"));
    auto *logging_actions = new QHBoxLayout;
    auto *select_all_categories = new QPushButton(fxm_tr("OBSTitles.SelectAll"), logging_page);
    auto *select_no_categories = new QPushButton(fxm_tr("OBSTitles.SelectNone"), logging_page);
    logging_actions->addWidget(select_all_categories);
    logging_actions->addWidget(select_no_categories);
    logging_actions->addStretch(1);
    logging_layout->addLayout(logging_actions);
    QVector<QPair<QString, QCheckBox *>> category_checks;
    QMap<QString, QVBoxLayout *> category_group_layouts;
    for (const TitleLogCategory &category : TitleLogger::categories()) {
        if (category.group == QStringLiteral("OBS source"))
            continue;
        QVBoxLayout *group_layout = category_group_layouts.value(category.group, nullptr);
        if (!group_layout) {
            group_layout = new QVBoxLayout;
            group_layout->setContentsMargins(0, 6, 0, 0);
            group_layout->setSpacing(4);
            logging_layout->addLayout(group_layout);
            group_layout->addWidget(flux::workspace::make_label(category.group, "hint", logging_page));
            category_group_layouts.insert(category.group, group_layout);
        }
        auto *check = new FxmSwitch(category.display_name, logging_page);
        check->setChecked(TitlePreferences::logging_category_enabled(
            category.key, category.default_enabled));
        check->setToolTip(category.description);
        group_layout->addWidget(check);
        category_checks.push_back(qMakePair(category.key, check));
    }
    logging_layout->addStretch(1);

    for (QPushButton *button : dialog->findChildren<QPushButton *>())
        button->setAutoDefault(false);
    auto refresh_open_editor_autosave = []() {
        for (QWidget *widget : QApplication::topLevelWidgets()) {
            if (auto *open_editor = qobject_cast<TitleEditor *>(widget))
                open_editor->update_autosave_timer();
        }
    };
    connect(autosave_enabled, &QCheckBox::toggled, dialog,
            [autosave_interval, refresh_open_editor_autosave](bool enabled) {
                autosave_interval->setEnabled(enabled);
                TitlePreferences::set_autosave_enabled(enabled);
                refresh_open_editor_autosave();
                FXM_LOG_INFO("Preferences", QStringLiteral("Set autosave enabled=%1").arg(enabled));
            });
    connect(autosave_interval, QOverload<int>::of(&QSpinBox::valueChanged), dialog,
            [refresh_open_editor_autosave](int minutes) {
                TitlePreferences::set_autosave_interval_minutes(minutes);
                refresh_open_editor_autosave();
                FXM_LOG_INFO("Preferences", QStringLiteral("Set autosave interval=%1 minute(s)").arg(minutes));
            });
    connect(preview_audio_device,
            QOverload<int>::of(&QComboBox::currentIndexChanged), dialog,
            [preview_audio_device](int index) {
                if (index < 0)
                    return;
                const QString device_id =
                    preview_audio_device->itemData(index).toString();
                TitlePreferences::set_preview_audio_device_id(device_id);
                for (QWidget *widget : QApplication::topLevelWidgets()) {
                    if (auto *open_editor = qobject_cast<TitleEditor *>(widget)) {
                        open_editor->release_editor_audio_preview();
                        open_editor->sync_editor_audio_preview(true);
                    }
                }
                FXM_LOG_INFO(
                    "Preferences",
                    QStringLiteral("Set preview audio device=%1")
                        .arg(device_id.isEmpty()
                                 ? QStringLiteral("system-default")
                                 : device_id));
            });
    connect(editor_theme, QOverload<int>::of(&QComboBox::currentIndexChanged),
            dialog, [editor_theme](int index) {
                auto *application = qobject_cast<QApplication *>(QCoreApplication::instance());
                if (!application || index < 0)
                    return;
                const auto theme = fxm::editor::editor_theme_from_id(
                    editor_theme->itemData(index).toString());
                fxm::editor::set_current_editor_theme(*application, theme);
                FXM_LOG_INFO("Preferences", QStringLiteral("Set editor theme=%1")
                    .arg(fxm::editor::editor_theme_id(theme)));
            });
    connect(cache_enabled, &QCheckBox::toggled, dialog, [](bool enabled) {
        FXM_LOG_INFO("Preferences", QStringLiteral("Set cache enabled=%1").arg(enabled));
        CacheManager::instance().setCacheEnabled(enabled);
    });
    connect(ram_limit, QOverload<int>::of(&QSpinBox::valueChanged), dialog, [](int value) {
        FXM_LOG_INFO("Preferences", QStringLiteral("Set RAM cache limit=%1 MB").arg(value));
        CacheManager::instance().setRamCacheLimitMb(value);
    });
    connect(shadow_map_size, QOverload<int>::of(&QComboBox::currentIndexChanged),
            dialog, [shadow_map_size]() {
                const int pixels = shadow_map_size->currentData().toInt();
                TitlePreferences::set_shadow_map_size_px(pixels);
                FXM_LOG_INFO("Preferences", QStringLiteral("Set shadowmap size=%1 px").arg(pixels));
                for (QWidget *widget : QApplication::topLevelWidgets()) {
                    if (auto *open_editor = qobject_cast<TitleEditor *>(widget)) {
                        if (open_editor->canvas_)
                            open_editor->canvas_->refresh_preview();
                    }
                }
            });
    auto refresh_previews = []() {
        for (QWidget *widget : QApplication::topLevelWidgets()) {
            if (auto *open_editor = qobject_cast<TitleEditor *>(widget)) {
                if (open_editor->canvas_)
                    open_editor->canvas_->refresh_preview();
            }
        }
    };
    connect(antialiasing_3d, QOverload<int>::of(&QComboBox::currentIndexChanged),
            dialog, [antialiasing_3d, refresh_previews]() {
                const int factor = antialiasing_3d->currentData().toInt();
                TitlePreferences::set_depth_supersample_factor(factor);
                FXM_LOG_INFO("Preferences", QStringLiteral("Set 3D supersampling=%1").arg(factor));
                refresh_previews();
            });
    connect(mesh_simplification, QOverload<int>::of(&QComboBox::currentIndexChanged),
            dialog, [mesh_simplification, refresh_previews]() {
                const int level = mesh_simplification->currentData().toInt();
                TitlePreferences::set_mesh_simplification_level(level);
                FXM_LOG_INFO("Preferences", QStringLiteral("Set 3D mesh simplification=%1").arg(level));
                refresh_previews();
            });
    connect(occlusion_enabled, &QCheckBox::toggled, dialog,
            [refresh_previews](bool enabled) {
                TitlePreferences::set_ambient_occlusion_enabled(enabled);
                FXM_LOG_INFO("Preferences", QStringLiteral("Set ambient occlusion=%1").arg(enabled ? 1 : 0));
                refresh_previews();
            });
    connect(occlusion_intensity, QOverload<int>::of(&QSpinBox::valueChanged),
            dialog, [refresh_previews](int value) {
                TitlePreferences::set_ambient_occlusion_intensity_percent(value);
                refresh_previews();
            });
    connect(occlusion_radius, QOverload<int>::of(&QSpinBox::valueChanged),
            dialog, [refresh_previews](int value) {
                TitlePreferences::set_ambient_occlusion_radius_px(value);
                refresh_previews();
            });
    connect(planar_reflections, &QCheckBox::toggled, dialog,
            [refresh_previews](bool enabled) {
                TitlePreferences::set_planar_reflections_enabled(enabled);
                FXM_LOG_INFO("Preferences", QStringLiteral("Set planar reflections=%1").arg(enabled ? 1 : 0));
                refresh_previews();
            });
    connect(screen_space_reflections, &QCheckBox::toggled, dialog,
            [refresh_previews](bool enabled) {
                TitlePreferences::set_screen_space_reflections_enabled(enabled);
                FXM_LOG_INFO("Preferences", QStringLiteral("Set screen-space reflections=%1").arg(enabled ? 1 : 0));
                refresh_previews();
            });
    connect(ray_tracing, &QCheckBox::toggled, dialog,
            [refresh_previews, sync_ray](bool enabled) {
                TitlePreferences::set_ray_tracing_enabled(enabled);
                FXM_LOG_INFO("Preferences", QStringLiteral("Set ray tracing=%1").arg(enabled ? 1 : 0));
                sync_ray();
                refresh_previews();
            });
    connect(ray_reconstruction, &QCheckBox::toggled, dialog,
            [refresh_previews, sync_ray](bool enabled) {
                TitlePreferences::set_ray_reconstruction_enabled(enabled);
                FXM_LOG_INFO("Preferences", QStringLiteral("Set ray reconstruction=%1").arg(enabled ? 1 : 0));
                sync_ray();
                refresh_previews();
            });
    connect(ray_upscaler, &QButtonGroup::idClicked, dialog,
            [refresh_previews, sync_ray](int upscaler) {
                TitlePreferences::set_ray_upscaler(upscaler);
                FXM_LOG_INFO("Preferences", QStringLiteral("Set ray upscaler=%1").arg(upscaler));
                sync_ray();
                refresh_previews();
            });
    connect(ray_upscale_quality, &QButtonGroup::idClicked, dialog,
            [refresh_previews, sync_ray](int quality) {
                TitlePreferences::set_ray_upscale_quality(quality);
                FXM_LOG_INFO("Preferences", QStringLiteral("Set ray upscale quality=%1").arg(quality));
                sync_ray();
                refresh_previews();
            });
    connect(disk_path, &QLineEdit::editingFinished, dialog, [disk_path]() {
        CacheManager::instance().setDiskCacheLocation(disk_path->text());
        disk_path->setText(CacheManager::instance().diskCacheLocation());
    });
    connect(browse_cache, &QPushButton::clicked, dialog, [dialog, disk_path]() {
        const QString path = QFileDialog::getExistingDirectory(dialog, fxm_tr("OBSTitles.DiskCacheFolder"),
                                                               disk_path->text());
        if (path.isEmpty())
            return;
        disk_path->setText(path);
        FXM_LOG_INFO("Preferences", QStringLiteral("Set disk cache location=%1").arg(path));
        CacheManager::instance().setDiskCacheLocation(path);
    });
    connect(clear_cache_now, &QPushButton::clicked, dialog, []() {
        FXM_LOG_INFO("Preferences", QStringLiteral("Clear cache now requested"));
        CacheManager::instance().clearAll();
    });
    connect(clear_cache_on_exit, &QCheckBox::toggled, dialog, [](bool enabled) {
        FXM_LOG_INFO("Preferences", QStringLiteral("Set clear cache on exit=%1").arg(enabled));
        TitlePreferences::set_clear_cache_on_exit(enabled);
    });
    connect(reset_all_settings, &QPushButton::clicked, dialog, [dialog]() {
        const auto answer = QMessageBox::warning(
            dialog, fxm_tr("OBSTitles.ResetAllFluxMotionSettings2"),
            QStringLiteral(
                "This permanently deletes all Flux Motion settings, Windows registry entries, "
                "titles, layouts, presets, palettes, installed user effects, cache files and logs.\n\n"
                "This cannot be undone and OBS must be restarted. Continue?"),
            QMessageBox::Reset | QMessageBox::Cancel, QMessageBox::Cancel);
        if (answer != QMessageBox::Reset)
            return;

        const auto final_answer = QMessageBox::critical(
            dialog, fxm_tr("OBSTitles.ConfirmPermanentDeletion"),
            fxm_tr("OBSTitles.DeleteAllFluxMotionSettingsRegistryEntries"),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (final_answer != QMessageBox::Yes)
            return;

        const QStringList failures = fxm_reset_all_user_data();
        QMessageBox::information(
            dialog, fxm_tr("OBSTitles.ResetComplete"),
            failures.isEmpty()
                ? fxm_tr("OBSTitles.AllFluxMotionSettingsRegistryEntriesAnd")
                : fxm_tr("OBSTitles.TheResetCompletedButSomeInUse")
                      .arg(failures.join(QLatin1Char('\n'))));
        dialog->close();
    });
    connect(logging_enabled, &QCheckBox::toggled, dialog, [](bool enabled) {
        TitlePreferences::set_logging_enabled(enabled);
        FXM_LOG_INFO("Preferences", QStringLiteral("Set logging enabled=%1").arg(enabled));
    });
    connect(logging_level, QOverload<int>::of(&QComboBox::currentIndexChanged),
            dialog, [logging_level](int index) {
        TitlePreferences::set_logging_level(logging_level->itemData(index).toInt());
    });
    auto apply_log_directory = [logging_path, current_session_log]() {
        const QString requested = logging_path->text().trimmed();
        if (requested.isEmpty()) {
            logging_path->setText(TitlePreferences::logging_directory());
            return;
        }
        TitlePreferences::set_logging_directory(requested);
        const QString directory = TitlePreferences::logging_directory();
        TitleLogger::relocateCurrentSession(directory);
        logging_path->setText(directory);
        current_session_log->setText(TitleLogger::currentSessionFilePath());
    };
    connect(logging_path, &QLineEdit::editingFinished, dialog, apply_log_directory);
    connect(browse_log, &QPushButton::clicked, dialog,
            [dialog, logging_path, apply_log_directory]() {
        const QString path = QFileDialog::getExistingDirectory(
            dialog, fxm_tr("OBSTitles.LogFolder"), logging_path->text());
        if (path.isEmpty()) return;
        logging_path->setText(path);
        apply_log_directory();
    });
    connect(mirror_obs, &QCheckBox::toggled, dialog, [](bool enabled) {
        TitlePreferences::set_logging_mirror_to_obs(enabled);
    });
    for (const auto &entry : category_checks) {
        const QString category_key = entry.first;
        connect(entry.second, &QCheckBox::toggled, dialog,
                [category_key](bool enabled) {
            TitlePreferences::set_logging_category_enabled(category_key, enabled);
        });
    }
    connect(select_all_categories, &QPushButton::clicked, dialog,
            [category_checks]() {
        for (const auto &entry : category_checks) entry.second->setChecked(true);
    });
    connect(select_no_categories, &QPushButton::clicked, dialog,
            [category_checks]() {
        for (const auto &entry : category_checks) entry.second->setChecked(false);
    });
    connect(open_log_folder, &QPushButton::clicked, dialog, []() {
        QDesktopServices::openUrl(QUrl::fromLocalFile(
            QFileInfo(TitleLogger::currentSessionFilePath()).absolutePath()));
    });
    connect(clear_log, &QPushButton::clicked, dialog, []() {
        QFile file(TitleLogger::currentSessionFilePath());
        if (file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text))
            file.close();
        FXM_LOG_INFO("Preferences", QStringLiteral("Cleared current session log"));
    });
    auto format_cache_bytes = [](quint64 bytes) {
        const double mib = (double)bytes / 1024.0 / 1024.0;
        if (mib < 1024.0)
            return QStringLiteral("%1 MB").arg(mib, 0, 'f', 1);
        return QStringLiteral("%1 GB").arg(mib / 1024.0, 0, 'f', 2);
    };
    auto update_cache_usage = [cache_usage, format_cache_bytes]() {
        CacheManager &cache = CacheManager::instance();
        cache_usage->setText(fxm_tr("OBSTitles.CacheUsageSummary")
                                 .arg(format_cache_bytes(cache.ramBytesUsed()),
                                      format_cache_bytes(cache.ramBytesLimit()),
                                      format_cache_bytes(cache.diskBytesUsed())));
    };
    update_cache_usage();
    connect(&CacheManager::instance(), &CacheManager::diagnosticsChanged, dialog, update_cache_usage);
    connect(&CacheManager::instance(), &CacheManager::cacheEnabledChanged, dialog, [cache_enabled](bool enabled) {
        if (cache_enabled->isChecked() == enabled) return;
        QSignalBlocker blocker(cache_enabled);
        cache_enabled->setChecked(enabled);
    });

    dialog->show();
    dialog->raise();
    dialog->activateWindow();
}



void TitleEditor::update_display_refresh_pacing()
{
    if (shutting_down_)
        return;
    QScreen *screen = nullptr;
    if (windowHandle())
        screen = windowHandle()->screen();
    if (!screen)
        screen = QGuiApplication::screenAt(frameGeometry().center());
    if (!screen)
        screen = QApplication::primaryScreen();

    double hz = screen ? screen->refreshRate() : 60.0;
    if (!std::isfinite(hz) || hz < 1.0)
        hz = 60.0;
    hz = std::clamp(hz, 1.0, 1000.0);
    display_refresh_hz_ = hz;
    if (canvas_)
        canvas_->set_display_refresh_rate(hz);

    // Only GUI/canvas editing follows the monitor cadence. Playback remains
    // locked to the project/OBS frame rate through play_timer_.
    if (gui_refresh_timer_) {
        /* This is a maximum editing refresh rate, therefore round upward:
         * e.g. 75 Hz becomes 14 ms rather than 13 ms (>75 Hz). */
        gui_refresh_timer_->setInterval(
            std::max(1, static_cast<int>(std::ceil(1000.0 / hz))));
        /* Started only for an explicit pointer interaction by eventFilter(). */
    }

}

bool TitleEditor::playback_pointer_event_already_passed(const QEvent *event) const
{
    /* Qt allocates delivery events on the stack, so the address alone repeats
     * across unrelated moves. Same address, timestamp and position identify
     * one event propagating from a child to its parents. */
    if (!event || event != playback_pointer_passed_event_)
        return false;
    const auto *point_event = static_cast<const QSinglePointEvent *>(event);
    return point_event->timestamp() == playback_pointer_passed_timestamp_ &&
        point_event->globalPosition() == playback_pointer_passed_global_;
}

void TitleEditor::deliver_trailing_playback_pointer()
{
    QWidget *target = playback_pointer_trailing_target_.data();
    playback_pointer_trailing_target_.clear();
    if (shutting_down_ || !target || !target->isVisible() ||
        QApplication::mouseButtons() != Qt::NoButton)
        return;
    const QPointF global = playback_pointer_trailing_global_;
    const QPointF local = target->mapFromGlobal(global);
    QMouseEvent move(QEvent::MouseMove, local, global, Qt::NoButton,
                     Qt::NoButton, playback_pointer_trailing_modifiers_);
    if (playback_pointer_view_clock_.isValid())
        playback_pointer_view_clock_.restart();
    else
        playback_pointer_view_clock_.start();
    delivering_coalesced_pointer_ = true;
    QCoreApplication::sendEvent(target, &move);
    delivering_coalesced_pointer_ = false;
}

bool TitleEditor::eventFilter(QObject *watched, QEvent *event)
{
    if (shutting_down_)
        return QMainWindow::eventFilter(watched, event);
    /* Every key and movement is the canvas' while it flies. */
    if (canvas_ && canvas_->flying())
        return QMainWindow::eventFilter(watched, event);

    const QEvent::Type type = event->type();
    switch (type) {
    case QEvent::LayoutRequest:
    case QEvent::Move:
    case QEvent::Resize:
    case QEvent::ParentAboutToChange:
    case QEvent::ParentChange:
    case QEvent::Show:
    case QEvent::Hide:
    case QEvent::ScreenChangeInternal:
    case QEvent::Polish:
    case QEvent::Wheel:
    case QEvent::MouseMove:
    case QEvent::HoverMove:
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonRelease:
    case QEvent::MouseButtonDblClick:
    case QEvent::KeyPress:
    case QEvent::FocusOut:
    case QEvent::ShortcutOverride:
        break;
    default:
        return QMainWindow::eventFilter(watched, event);
    }

    QWidget *watched_widget = qobject_cast<QWidget *>(watched);
    const bool watched_canvas_window = canvas_ && canvas_->windowHandle() &&
        watched == canvas_->windowHandle();
    const bool watched_in_editor = watched_canvas_window ||
        (watched_widget &&
         (watched_widget == this || isAncestorOf(watched_widget)));
    if (watched_in_editor && watched_widget &&
        (type == QEvent::Polish || type == QEvent::Show))
        fxm_apply_editor_field_style(watched_widget);
    auto *watched_dock = watched_in_editor
        ? qobject_cast<QDockWidget *>(watched_widget) : nullptr;

    /* High-polling-rate mice can enqueue hundreds of passive move/hover
     * events per second. During playback most inspector widgets only need
     * Enter/Leave for their hover state; forwarding every intermediate move
     * forces QSS hit testing and custom-widget paints on the same GUI thread
     * that schedules the next canvas frame. Keep continuous pointer delivery
     * for the canvas/timeline and for explicitly opted-in controls, while
     * coalescing passive intermediate movement to at most 30 Hz elsewhere. Press, drag,
     * wheel, tooltip and enter/leave events are unaffected. */
    /* The canvas and timeline used to be exempt. Every passive move there ran
     * the full hit-test chain (layer geometry at the playhead, guides, rulers,
     * handles, timeline rows) and marked the GPU overlay dirty, so a 1 kHz mouse
     * competed with the transport tick on the GUI thread. They now get one
     * delivery per project frame — the canvas only presents at that rate
     * anyway — plus a trailing delivery so hover and cursor shape settle on the
     * final pointer position. A move that propagates from a child to its
     * parent is the same QEvent and is never split. QWindow-level deliveries
     * (the native canvas) pass through: the widget delivery is coalesced. */
    if (playing_ && watched_in_editor && watched_widget &&
        !delivering_coalesced_pointer_ &&
        (type == QEvent::MouseMove || type == QEvent::HoverMove) &&
        QApplication::mouseButtons() == Qt::NoButton &&
        !playback_pointer_event_already_passed(event)) {
        const bool canvas_pointer_target = canvas_ &&
            (watched_widget == canvas_ || canvas_->isAncestorOf(watched_widget));
        const bool timeline_pointer_target = timeline_ &&
            (watched_widget == timeline_ || timeline_->isAncestorOf(watched_widget));
        const bool continuous_pointer_target =
            watched_widget->property("fxmContinuousPointerDuringPlayback").toBool();
        if (!continuous_pointer_target) {
            const bool view_target = canvas_pointer_target || timeline_pointer_target;
            constexpr qint64 kPassivePointerIntervalMs = 33;
            const double frame_rate = title_ ? std::max(1.0, title_->frame_rate) : 30.0;
            const qint64 view_interval_ms = std::clamp<qint64>(
                static_cast<qint64>(std::floor(1000.0 / frame_rate)),
                static_cast<qint64>(std::max(1.0, std::ceil(1000.0 / std::max(1.0, display_refresh_hz_)))),
                kPassivePointerIntervalMs);
            const qint64 interval_ms = view_target ? view_interval_ms
                                                   : kPassivePointerIntervalMs;
            QElapsedTimer &clock = view_target ? playback_pointer_view_clock_
                                               : playback_pointer_ui_clock_;
            if (clock.isValid() && clock.elapsed() < interval_ms) {
                if (view_target && type == QEvent::MouseMove &&
                    playback_pointer_trailing_timer_) {
                    auto *mouse_event = static_cast<QMouseEvent *>(event);
                    playback_pointer_trailing_target_ = canvas_pointer_target
                        ? static_cast<QWidget *>(canvas_) : watched_widget;
                    playback_pointer_trailing_global_ = mouse_event->globalPosition();
                    playback_pointer_trailing_modifiers_ = mouse_event->modifiers();
                    if (!playback_pointer_trailing_timer_->isActive())
                        playback_pointer_trailing_timer_->start(static_cast<int>(
                            std::max<qint64>(1, interval_ms - clock.elapsed())));
                }
                event->accept();
                return true;
            }
            if (clock.isValid())
                clock.restart();
            else
                clock.start();
            if (view_target && type == QEvent::MouseMove) {
                playback_pointer_trailing_target_.clear();
                if (playback_pointer_trailing_timer_)
                    playback_pointer_trailing_timer_->stop();
            }
            auto *point_event = static_cast<QSinglePointEvent *>(event);
            playback_pointer_passed_event_ = event;
            playback_pointer_passed_timestamp_ = point_event->timestamp();
            playback_pointer_passed_global_ = point_event->globalPosition();
        }
    }

    /* QEvent::LayoutRequest is emitted by ordinary per-frame label/transport
     * updates during playback. Treating it as a dock-layout transition stopped
     * GUI refresh pacing on nearly every frame. Real window/dock structure
     * changes are already covered by Move/Resize and the dock events below. */
    const bool main_window_layout_transition = watched == this &&
        (type == QEvent::Move || type == QEvent::Resize);
    const bool dock_structure_transition = watched_dock &&
        (type == QEvent::ParentAboutToChange || type == QEvent::ParentChange ||
         type == QEvent::Move || type == QEvent::Resize ||
         type == QEvent::Show || type == QEvent::Hide);
    /* Only this editor's own window/docks can suspend its presentation loop.
     * The application-wide filter also sees OBS' docks and dialogs; allowing
     * those events here caused apparently random 90 ms editor pauses. */
    if (main_window_layout_transition || dock_structure_transition) {
        FXM_LOG_TRACE("Performance", QStringLiteral(
            "Editor layout transition object=%1 event=%2")
            .arg(watched_widget ? watched_widget->objectName()
                                : QStringLiteral("<window>"))
            .arg(static_cast<int>(type)));
        dock_layout_transition_ = true;
        if (gui_refresh_timer_)
            gui_refresh_timer_->stop();
        if (layout_settle_timer_)
            layout_settle_timer_->start();
    }
    if (watched_dock && (type == QEvent::Move || type == QEvent::Resize)) {
        QTimer::singleShot(0, this, [this]() { save_editor_layout(); });
    }

    if (watched == this &&
        (type == QEvent::Show || type == QEvent::Move ||
         type == QEvent::ScreenChangeInternal)) {
        if (layout_settle_timer_)
            layout_settle_timer_->start();
        else
            QTimer::singleShot(0, this, &TitleEditor::update_display_refresh_pacing);
    }

    if (type == QEvent::MouseButtonPress && watched_in_editor &&
        gui_refresh_timer_ && !playing_ && !dock_layout_transition_) {
        auto *mouse_event = static_cast<QMouseEvent *>(event);
        if (mouse_event->button() != Qt::NoButton)
            gui_refresh_timer_->start();
    } else if (type == QEvent::MouseButtonRelease && gui_refresh_timer_) {
        auto *mouse_event = static_cast<QMouseEvent *>(event);
        if (mouse_event->buttons() == Qt::NoButton)
            gui_refresh_timer_->stop();
    }

    if (watched_in_editor) {
        if (auto *spin = qobject_cast<QAbstractSpinBox *>(watched_widget)) {
            if (type == QEvent::Polish || type == QEvent::Show) {
                spin->setButtonSymbols(QAbstractSpinBox::NoButtons);
                if (!spin->property("fxmDefaultValue").isValid()) {
                    if (auto *double_spin = qobject_cast<QDoubleSpinBox *>(spin))
                        spin->setProperty("fxmDefaultValue", double_spin->value());
                    else if (auto *int_spin = qobject_cast<QSpinBox *>(spin))
                        spin->setProperty("fxmDefaultValue", int_spin->value());
                }
            }
            /* With keyboard tracking on, Enter announces the value again even
             * when it is already applied, and each announcement would become an
             * undo step that changes nothing. Off, only a new value is sent. */
            if (type == QEvent::KeyPress && spin->keyboardTracking()) {
                const int key = static_cast<QKeyEvent *>(event)->key();
                if (key == Qt::Key_Return || key == Qt::Key_Enter) {
                    spin->setKeyboardTracking(false);
                    QTimer::singleShot(0, spin, [spin]() { spin->setKeyboardTracking(true); });
                }
            }
            if (type == QEvent::Wheel && spin->isEnabled()) {
                auto *wheel = static_cast<QWheelEvent *>(event);
                const int steps = wheel->angleDelta().y() / 120;
                if (steps != 0) {
                    for (int i = 0; i < std::abs(steps); ++i)
                        steps > 0 ? spin->stepUp() : spin->stepDown();
                    wheel->accept();
                    return true;
                }
            }
        }
    }
    if (watched == title_lbl_ && event->type() == QEvent::MouseButtonDblClick) {
        auto *mouse_event = static_cast<QMouseEvent *>(event);
        if (mouse_event->button() == Qt::LeftButton) {
            begin_title_name_edit();
            event->accept();
            return true;
        }
    }

    if (watched == title_name_edit_) {
        if (event->type() == QEvent::KeyPress) {
            auto *key_event = static_cast<QKeyEvent *>(event);
            if (key_event->key() == Qt::Key_Escape) {
                commit_title_name_edit(false);
                key_event->accept();
                return true;
            }
        } else if (event->type() == QEvent::FocusOut) {
            commit_title_name_edit(false);
            return false;
        }
    }

    if (type != QEvent::KeyPress && type != QEvent::ShortcutOverride)
        return QMainWindow::eventFilter(watched, event);

    QWidget *focused_widget = QApplication::focusWidget();
    QWidget *active_window = QApplication::activeWindow();
    const bool focus_in_editor = focused_widget &&
        (focused_widget == this || isAncestorOf(focused_widget));
    const bool modal_child_active = active_window && active_window != this &&
        active_window->isWindow() && active_window->windowModality() != Qt::NonModal;
    /* A QWindow-backed canvas can own the key event without becoming a QWidget
     * descendant. Route commands whenever the focused/watched object belongs to
     * this editor, or this editor is the active top-level window. Only modal
     * child windows keep their own shortcut scope. */
    const bool editor_is_active = !modal_child_active &&
        (focus_in_editor || watched_in_editor || active_window == this);
    if ((event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress) && editor_is_active) {
        auto *key_event = static_cast<QKeyEvent *>(event);
        const bool shortcut_override = event->type() == QEvent::ShortcutOverride;
        const bool in_editor = editor_is_active ||
            (watched_widget &&
             (watched_widget == this || isAncestorOf(watched_widget)));
        const bool editing_value = editor_focus_accepts_text(focused_widget);
        const bool field_owns_undo = editor_field_owns_undo(focused_widget);
        const Qt::KeyboardModifiers shortcut_modifiers =
            key_event->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier |
                                      Qt::AltModifier | Qt::MetaModifier);
        const Qt::KeyboardModifiers tool_modifiers =
            shortcut_modifiers & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier);

        if (shortcut_override && in_editor && !editing_value) {
            /* Claim every editor command during ShortcutOverride, but never
             * execute it here. QWindow-backed canvas/viewport controls can
             * otherwise consume Space or tool keys before the real KeyPress
             * reaches this filter. Executing commands during ShortcutOverride
             * is also incorrect and can cause duplicate/uneven activation. */
            const bool canvas_has_focus = watched_canvas_window ||
                (canvas_ &&
                 (focused_widget == canvas_ || watched_widget == canvas_));
            const bool plain_tool_key =
                tool_modifiers == Qt::NoModifier &&
                (key_event->key() == Qt::Key_V ||
                 key_event->key() == Qt::Key_A ||
                 (!canvas_has_focus && key_event->key() == Qt::Key_E) ||
                 key_event->key() == Qt::Key_P ||
                 key_event->key() == Qt::Key_M ||
                 key_event->key() == Qt::Key_L ||
                 key_event->key() == Qt::Key_T ||
                 key_event->key() == Qt::Key_I ||
                 key_event->key() == Qt::Key_G);
            const bool editor_command =
                key_event->matches(QKeySequence::Undo) ||
                key_event->matches(QKeySequence::Redo) ||
                (key_event->key() == Qt::Key_Z &&
                 shortcut_modifiers == (Qt::ControlModifier | Qt::ShiftModifier)) ||
                (key_event->key() == Qt::Key_Y &&
                 shortcut_modifiers == Qt::ControlModifier) ||
                key_event->matches(QKeySequence::New) ||
                key_event->matches(QKeySequence::Save) ||
                key_event->matches(QKeySequence::Copy) ||
                key_event->matches(QKeySequence::Cut) ||
                key_event->matches(QKeySequence::Paste) ||
                key_event->key() == Qt::Key_Delete ||
                key_event->key() == Qt::Key_Backspace ||
                (key_event->key() == Qt::Key_D &&
                 shortcut_modifiers == Qt::ControlModifier) ||
                (key_event->key() == Qt::Key_G &&
                 (shortcut_modifiers == Qt::ControlModifier ||
                  shortcut_modifiers == (Qt::ControlModifier | Qt::ShiftModifier))) ||
                (key_event->key() == Qt::Key_R &&
                 shortcut_modifiers == Qt::ControlModifier) ||
                (key_event->key() == Qt::Key_QuoteLeft &&
                 shortcut_modifiers == Qt::ControlModifier) ||
                (key_event->key() == Qt::Key_Semicolon &&
                 shortcut_modifiers == Qt::ControlModifier) ||
                (key_event->key() == Qt::Key_Space &&
                 shortcut_modifiers == Qt::NoModifier &&
                 QApplication::mouseButtons() == Qt::NoButton) ||
                ((key_event->key() == Qt::Key_Left ||
                  key_event->key() == Qt::Key_Right) &&
                 shortcut_modifiers == Qt::NoModifier) ||
                plain_tool_key;
            if (editor_command) {
                key_event->accept();
                return true;
            }
        }

        if (!shortcut_override && in_editor && !editing_value &&
            shortcut_modifiers == Qt::NoModifier &&
            (key_event->key() == Qt::Key_Left ||
             key_event->key() == Qt::Key_Right)) {
            if (key_event->key() == Qt::Key_Left)
                step_backward();
            else
                step_forward();
            key_event->accept();
            return true;
        }
