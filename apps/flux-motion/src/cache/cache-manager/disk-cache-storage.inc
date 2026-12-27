    while (!manifest.atEnd()) {
        const QJsonDocument doc = QJsonDocument::fromJson(manifest.readLine().trimmed());
        if (!doc.isObject())
            continue;
        const QJsonObject obj = doc.object();
        const int schema_version = obj.value(QStringLiteral("schema_version")).toInt(1);
        if (schema_version <= 0)
            continue;
        CacheFrameKey key;
        key.title_id = obj.value(QStringLiteral("title_id")).toString().left(256);
        key.content_hash = obj.value(QStringLiteral("content_hash")).toString().left(512);
        key.frame = obj.value(QStringLiteral("frame")).toInt(-1);
        key.width = obj.value(QStringLiteral("width")).toInt();
        key.height = obj.value(QStringLiteral("height")).toInt();
        if (key.title_id.isEmpty() || key.content_hash.isEmpty() ||
            key.frame < 0 || key.frame > 100000000 ||
            key.width <= 0 || key.width > 16384 ||
            key.height <= 0 || key.height > 16384)
            continue;
        const QString indexed_key = key.toString();
        if (indexed_keys_.contains(indexed_key))
            continue;
        QVector<TileRef> refs;
        if (!readFrameTileRefsLocked(key, refs)) {
            QFile::remove(pathForKey(key));
            continue;
        }
        QVector<QByteArray> digests;
        bool valid = true;
        digests.reserve(refs.size());
        for (const TileRef &ref : refs) {
            if (!QFileInfo::exists(pathForTileDigest(ref.digest))) {
                valid = false;
                break;
            }
            digests.push_back(ref.digest);
        }
        if (!valid) {
            QFile::remove(pathForKey(key));
            continue;
        }
        indexed_keys_[indexed_key] = key;
        frame_tile_digests_[indexed_key] = digests;
        addTileReferencesLocked(digests);
        indexed_frame_files.insert(QFileInfo(pathForKey(key)).fileName());
    }
    manifest.close();

    QDir dir(cache_dir_);
    for (const QFileInfo &frame : dir.entryInfoList(
             QStringList() << QStringLiteral("*.ogsf"), QDir::Files)) {
        if (!indexed_frame_files.contains(frame.fileName()))
            QFile::remove(frame.absoluteFilePath());
    }
    for (const QFileInfo &tile : dir.entryInfoList(
             QStringList() << QStringLiteral("*.ogst"), QDir::Files)) {
        const QByteArray digest = QByteArray::fromHex(
            tile.completeBaseName().toLatin1());
        if (!tile_ref_counts_.contains(digest))
            QFile::remove(tile.absoluteFilePath());
    }
    rewriteManifestLocked();
    rebuildIndexedMembershipLocked();
}

quint64 DiskFrameCache::scanBytesUsed() const
{
    quint64 total = 0;
    QDir dir(cache_dir_);
    if (!dir.exists())
        return total;
    for (const QFileInfo &file : dir.entryInfoList(
             QStringList() << QStringLiteral("*.ogsf")
                           << QStringLiteral("*.ogst"), QDir::Files))
        total += (quint64)file.size();
    return total;
}

QString DiskFrameCache::manifestPath() const
{
    return QDir(cache_dir_).filePath(QStringLiteral("manifest.jsonl"));
}

void DiskFrameCache::appendManifestEntry(const CacheFrameKey &key) const
{
    QDir().mkpath(cache_dir_);
    QFile manifest(manifestPath());
    if (!manifest.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text))
        return;
    QJsonObject obj;
    obj.insert(QStringLiteral("schema_version"),
               fxm::serialization::kCurrentProxyManifestSchemaVersion);
    obj.insert(QStringLiteral("development_version"),
               fxm::serialization::kCurrentDevelopmentVersion);
    obj.insert(QStringLiteral("title_id"), key.title_id);
    obj.insert(QStringLiteral("content_hash"), key.content_hash);
    obj.insert(QStringLiteral("frame"), key.frame);
    obj.insert(QStringLiteral("width"), key.width);
    obj.insert(QStringLiteral("height"), key.height);
    manifest.write(QJsonDocument(obj).toJson(QJsonDocument::Compact));
    manifest.write("\n");
}

void DiskFrameCache::rewriteManifestLocked() const
{
    QDir().mkpath(cache_dir_);
    QSaveFile manifest(manifestPath());
    if (!manifest.open(QIODevice::WriteOnly | QIODevice::Text))
        return;
    for (auto it = indexed_keys_.cbegin(); it != indexed_keys_.cend(); ++it) {
        const CacheFrameKey &key = it.value();
        QJsonObject obj;
        obj.insert(QStringLiteral("schema_version"),
                   fxm::serialization::kCurrentProxyManifestSchemaVersion);
        obj.insert(QStringLiteral("development_version"),
                   fxm::serialization::kCurrentDevelopmentVersion);
        obj.insert(QStringLiteral("title_id"), key.title_id);
        obj.insert(QStringLiteral("content_hash"), key.content_hash);
        obj.insert(QStringLiteral("frame"), key.frame);
        obj.insert(QStringLiteral("width"), key.width);
        obj.insert(QStringLiteral("height"), key.height);
        if (manifest.write(QJsonDocument(obj).toJson(QJsonDocument::Compact)) < 0 ||
            manifest.write("\n") != 1) {
            manifest.cancelWriting();
            return;
        }
    }
    manifest.commit();
}



CacheInvalidationManager::CacheInvalidationManager(QObject *parent) : QObject(parent) {}

int CacheInvalidationManager::frameForTime(double t) const
{
    return cache_frame_index_for_time(t, cache_obs_frame_rate());
}

void CacheInvalidationManager::invalidateAll(const std::shared_ptr<Title> &title)
{
    if (!title) return;
    emit rangeInvalidated(QString::fromStdString(title->id), 0,
                          cache_last_frame_for_title(*title, cache_obs_frame_rate()));
}

void CacheInvalidationManager::invalidateRange(const std::shared_ptr<Title> &title, double start, double end)
{
    if (!title) return;
    if (end < start) std::swap(start, end);
    const int max_frame = cache_last_frame_for_title(*title, cache_obs_frame_rate());
    emit rangeInvalidated(QString::fromStdString(title->id),
                          std::clamp(frameForTime(std::clamp(start, 0.0, title->duration)), 0, max_frame),
                          std::clamp(frameForTime(std::clamp(end, 0.0, title->duration)), 0, max_frame));
}

void CacheInvalidationManager::invalidateLayer(const std::shared_ptr<Title> &title, const std::string &layer_id)
{
    if (!title) return;
    auto layer = title->find_layer(layer_id);
    if (!layer) {
        invalidateAll(title);
        return;
    }
    invalidateRange(title, layer->in_time, layer->out_time);
}

struct CacheManager::WorkerPipeline {
    struct PendingReadback {
        RenderQueueManager::Job job;
        TitleGpuReadbackTicket ticket;
        QImage previous;
        bool was_stale = false;
        bool had_previous = false;
        QString live_state_key;
        QString temporal_state_key;
    };

    std::deque<PendingReadback> pending_readbacks;
};

CacheManager &CacheManager::instance()
{
    static CacheManager manager;
    return manager;
}

CacheManager::CacheManager(QObject *parent)
    : QObject(parent),
      ram_cache_(this),
      disk_cache_(this),
      state_tracker_(this),
      queue_(this),
      invalidation_(this),
      worker_pipeline_(std::make_unique<WorkerPipeline>())
{
    cache_enabled_.store(TitlePreferences::cache_enabled());
    set_backdrop_influence_disabled(cache_enabled_.load());
    paused_.store(!cache_enabled_.load());
    queue_.setAcceptingJobs(cache_enabled_.load());
    connect(&queue_, &RenderQueueManager::queueChanged, this, [this]() {
        wakeWorker();
        scheduleQueueChanged();
    }, Qt::DirectConnection);
    connect(&state_tracker_, &CacheStateTracker::stateChanged, this,
            [this](const QString &title_id, int first_frame, int last_frame) {
                scheduleCacheStatesChanged(title_id, first_frame, last_frame);
            }, Qt::DirectConnection);
    connect(&invalidation_, &CacheInvalidationManager::rangeInvalidated, this,
            [this](const QString &title_id, int first, int last) {
                /* An in-flight job is no longer valid after an edit. A per-title
                 * generation closes the dequeue/cancel race without touching UI
                 * objects or the renderer from the caller thread. */
                {
                    std::lock_guard<std::recursive_mutex> publication_lock(publication_mutex_);
                    bumpTitleGeneration(title_id);
                    queue_.cancelTitle(title_id);
                }
                /* cancelTitle() removes all queued work for the generation, not
                 * just the edited frame range. Relinquish every transient owner
                 * before marking the actually edited range stale, otherwise an
                 * unaffected cancelled frame (or cue row) can remain Queued
                 * forever with no worker responsible for it. */
                resetCancelledWorkState(title_id);
                const QSet<CacheFrameKey> retained =
                    retained_keys_by_title_.take(title_id);
                state_tracker_.markRange(title_id, first, last, FrameCacheState::Stale,
                                         &retained);
                wakeWorker();
            });
    const quint64 initial_ram_budget =
        (quint64)TitlePreferences::cache_ram_limit_mb() * 1024ull * 1024ull;
    const quint64 compatibility_ram_budget = std::clamp<quint64>(
        initial_ram_budget / 8ull,
        16ull * 1024ull * 1024ull,
        64ull * 1024ull * 1024ull);
    ram_cache_.setMaxBytes(compatibility_ram_budget);
    title_gpu_frame_cache_set_budget(
        initial_ram_budget > compatibility_ram_budget
            ? initial_ram_budget - compatibility_ram_budget
            : initial_ram_budget);
    worker_thread_ = std::thread(&CacheManager::workerLoop, this);
    wakeWorker();
    FXM_LOG_INFO("Cache", QStringLiteral("CacheManager initialized enabled=%1 ramLimitMb=%2 disk=%3 worker=background")
                              .arg(cache_enabled_.load())
                              .arg(TitlePreferences::cache_ram_limit_mb())
                              .arg(disk_cache_.cacheDirectory()));
}

CacheManager::~CacheManager()
{
    shutdownWorker();
}

void CacheManager::scheduleQueueChanged()
{
    {
        std::lock_guard<std::mutex> lock(ui_notification_mutex_);
        pending_queue_changed_ = true;
    }
    scheduleUiNotificationFlush();
}

void CacheManager::scheduleDiagnosticsChanged()
{
    {
        std::lock_guard<std::mutex> lock(ui_notification_mutex_);
        pending_diagnostics_changed_ = true;
    }
    scheduleUiNotificationFlush();
}

void CacheManager::scheduleFrameReady(const QString &title_id, int frame)
{
    {
        std::lock_guard<std::mutex> lock(ui_notification_mutex_);
        pending_frame_ready_[title_id].insert(frame);
    }
    scheduleUiNotificationFlush();
}

void CacheManager::scheduleLiveCueStateChanged(const QString &title_id, int row)
{
    {
        std::lock_guard<std::mutex> lock(ui_notification_mutex_);
        pending_live_cue_rows_[title_id].insert(row);
    }
    scheduleUiNotificationFlush();
}

void CacheManager::scheduleCacheStatesChanged(const QString &title_id,
                                              int first_frame,
                                              int last_frame)
{
    if (last_frame < first_frame)
        std::swap(first_frame, last_frame);
    {
        std::lock_guard<std::mutex> lock(ui_notification_mutex_);
        const auto it = pending_cache_state_ranges_.find(title_id);
        if (it == pending_cache_state_ranges_.end()) {
            pending_cache_state_ranges_.insert(title_id,
                                               qMakePair(first_frame, last_frame));
        } else {
            it.value().first = std::min(it.value().first, first_frame);
            it.value().second = std::max(it.value().second, last_frame);
        }
    }
    scheduleUiNotificationFlush();
}

void CacheManager::scheduleUiNotificationFlush()
{
    bool expected = false;
    if (!ui_notification_flush_scheduled_.compare_exchange_strong(expected, true)) {
        fxm::perf::add(fxm::perf::Counter::UiNotificationsCoalesced);
        return;
    }

    /* Cache production happens on worker threads. Deliver one compact UI burst
     * per display-sized interval instead of one queued Qt event per frame. */
    QMetaObject::invokeMethod(this, [this]() {
        QTimer::singleShot(33, this, [this]() { flushUiNotifications(); });
    }, Qt::QueuedConnection);
}

void CacheManager::flushUiNotifications()
{
    fxm::perf::add(fxm::perf::Counter::UiNotificationFlushes);
    bool queue_changed = false;
    bool diagnostics_changed = false;
    QHash<QString, QPair<int, int>> cache_state_ranges;
    QHash<QString, QSet<int>> ready_frames;
    QHash<QString, QSet<int>> live_cue_rows;
    {
        std::lock_guard<std::mutex> lock(ui_notification_mutex_);
        queue_changed = pending_queue_changed_;
        diagnostics_changed = pending_diagnostics_changed_;
        pending_queue_changed_ = false;
        pending_diagnostics_changed_ = false;
        cache_state_ranges.swap(pending_cache_state_ranges_);
        ready_frames.swap(pending_frame_ready_);
        live_cue_rows.swap(pending_live_cue_rows_);
        ui_notification_flush_scheduled_.store(false);
    }

    if (queue_changed)
        emit queueChanged();
    for (auto it = cache_state_ranges.cbegin(); it != cache_state_ranges.cend(); ++it)
        emit cacheStatesChanged(it.key(), it.value().first, it.value().second);
    for (auto it = ready_frames.cbegin(); it != ready_frames.cend(); ++it) {
        for (const int frame : it.value())
            emit frameReady(it.key(), frame);
    }
    for (auto it = live_cue_rows.cbegin(); it != live_cue_rows.cend(); ++it) {
        for (const int row : it.value())
            emit liveCueStateChanged(it.key(), row);
    }
    if (diagnostics_changed)
        emit diagnosticsChanged();

    bool has_pending = false;
    {
        std::lock_guard<std::mutex> lock(ui_notification_mutex_);
        has_pending = pending_queue_changed_ || pending_diagnostics_changed_ ||
                      !pending_cache_state_ranges_.isEmpty() ||
                      !pending_frame_ready_.isEmpty() ||
                      !pending_live_cue_rows_.isEmpty();
    }
    if (has_pending)
        scheduleUiNotificationFlush();
}

void CacheManager::shutdownWorker()
{
    if (worker_stop_.exchange(true)) {
        if (worker_thread_.joinable())
            worker_thread_.join();
        return;
    }
    queue_.setAcceptingJobs(false);
    fxm::video::FrameRuntime::instance().clear();
    worker_cv_.notify_all();
    if (worker_thread_.joinable())
        worker_thread_.join();
}

void CacheManager::wakeWorker()
{
    worker_cv_.notify_one();
}

quint64 CacheManager::titleGeneration(const QString &title_id) const
{
    std::lock_guard<std::mutex> lock(generation_mutex_);
    return title_generations_.value(title_id, 0);
}

void CacheManager::bumpTitleGeneration(const QString &title_id)
{
    if (title_id.isEmpty())
        return;
    std::lock_guard<std::mutex> lock(generation_mutex_);
    title_generations_[title_id] = title_generations_.value(title_id, 0) + 1;
}

bool CacheManager::jobIsCurrent(const RenderQueueManager::Job &job) const
{
    return cache_enabled_.load() &&
           job.cache_epoch == cache_epoch_.load() &&
           job.title_generation == titleGeneration(job.key.title_id);
}

std::shared_ptr<Title> CacheManager::snapshotForJob(const std::shared_ptr<Title> &title,
                                                    const QString &revision,
                                                    const CacheFrameKey &key)
{
    if (!title)
        return nullptr;
    const QString snapshot_key = QStringLiteral("%1|%2|%3x%4")
        .arg(key.title_id, revision)
        .arg(key.width)
        .arg(key.height);
    {
        std::lock_guard<std::mutex> lock(snapshot_mutex_);
        auto it = job_snapshots_.find(snapshot_key);
        if (it != job_snapshots_.end()) {
            if (auto existing = it.value().lock())
                return existing;
            job_snapshots_.erase(it);
        }
    }

    auto snapshot = clone_title_snapshot(title);
    if (!snapshot)
        return nullptr;
    {
        std::lock_guard<std::mutex> lock(snapshot_mutex_);
        /* Keep the lookup bounded across long editing sessions. Entries are
         * weak: queued/in-flight jobs own snapshots, not this index. */
        if (job_snapshots_.size() > 128) {
            for (auto it = job_snapshots_.begin(); it != job_snapshots_.end();) {
                if (it.value().expired())
                    it = job_snapshots_.erase(it);
                else
                    ++it;
            }
        }
        job_snapshots_[snapshot_key] = snapshot;
    }
    return snapshot;
}

double CacheManager::effectiveFrameRate() const
{
    return cache_obs_frame_rate();
}

QString CacheManager::contentHashForTitle(const Title &title) const
{
    return contentHash(title);
}

bool CacheManager::visualStateCurrent(const Title &title) const
{
    return visualHashUnchanged(title);
}

int CacheManager::frameForTime(double t) const
{
    return cache_frame_index_for_time(t, effectiveFrameRate());
}

double CacheManager::timeForFrame(int frame) const
{
    return cache_time_for_frame(frame, effectiveFrameRate());
}

QString CacheManager::frameContentHash(const Title &title, const QString &revision,
                                       int frame) const
{
    const double fps = std::max(1.0, effectiveFrameRate());
    const QString table_key = QStringLiteral("%1|%2|%3")
        .arg(QString::fromStdString(title.id), revision)
        .arg(fps, 0, 'f', 3);
    QMutexLocker lock(&frame_signature_mutex_);
    std::shared_ptr<FrameSignatureTable> table =
        frame_signature_tables_.value(table_key);
    if (!table) {
        table = std::make_shared<FrameSignatureTable>();
        serializeVisualState(title, &table->source);
        table->source.margin = table->source.margin > 0.0 ? 4.0 / fps : 0.0;
        /* Memoize only under the revision this content really has. */
        if (contentHash(title) == revision) {
            frame_signature_tables_.insert(table_key, table);
            frame_signature_order_.push_back(table_key);
            while (frame_signature_order_.size() > 256)
                frame_signature_tables_.remove(frame_signature_order_.takeFirst());
        }
    }
    const auto known = table->frames.constFind(frame);
    if (known != table->frames.cend())
        return known.value();
    QCryptographicHash hash(QCryptographicHash::Sha1);
    hash.addData(QByteArray(kGpuRendererCacheAbi));
    hash.addData(fxm::cache_signature::frame_digest(
        table->source, static_cast<double>(frame) / fps));
    const QString result = QString::fromLatin1(hash.result().toHex());
    table->frames.insert(frame, result);
    return result;
}

QString CacheManager::contentHash(const Title &title) const
{
    return serializeVisualState(title, nullptr);
}

/* The one enumeration of everything that reaches a rendered pixel. With
 * `slices` it fills the per-frame pieces (see cache-frame-signature.h) from the
 * same fields instead of returning the whole-title hash. */
QString CacheManager::serializeVisualState(
    const Title &title, fxm::cache_signature::Source *slices) const
{
    QCryptographicHash hash(QCryptographicHash::Sha1);
    hash.addData(kGpuRendererCacheAbi);
    hash.addData("\0", 1);
    // Keep the identical byte sequence, but serialize into one stream instead
    // of allocating a buffer and stream for every scalar in every layer.
    QByteArray bytes;
    QDataStream stream(&bytes, QIODevice::WriteOnly);
    stream.setVersion(QDataStream::Qt_5_15);
    stream.setByteOrder(QDataStream::LittleEndian);
    QDataStream *out = &stream;
    auto add = [&](const auto &value) {
        *out << value;
    };
    /* Slicing: a keyframed property is recorded as a track at the offset it
     * would occupy instead of being written into the stream. */
    std::vector<std::pair<qsizetype, fxm::cache_signature::Track>> tracks;
    bool title_clock = true;
    bool whole_tracks = false;
    auto capture = [&](const auto &write) {
        QByteArray data;
        QDataStream scoped(&data, QIODevice::WriteOnly);
        scoped.setVersion(QDataStream::Qt_5_15);
        scoped.setByteOrder(QDataStream::LittleEndian);
        QDataStream *previous = out;
        out = &scoped;
        write();
        out = previous;
        return data;
    };
    auto record = [&](fxm::cache_signature::Track &&track) {
        track.title_clock = title_clock;
        track.whole = track.whole || whole_tracks;
        tracks.emplace_back(bytes.size(), std::move(track));
    };
    auto add_fill = [&](const RichTextFill &f) {
        add(f.type); add((quint32)f.color); add(f.gradient_type); add(f.gradient_spread);
        add((quint32)f.gradient_start_color); add((quint32)f.gradient_end_color);
        add(f.gradient_start_pos); add(f.gradient_end_pos);
        add(f.gradient_start_opacity); add(f.gradient_end_opacity); add(f.gradient_opacity);
        add(f.gradient_angle); add(f.gradient_center_x); add(f.gradient_center_y);
        add(f.gradient_scale); add(f.gradient_focal_x); add(f.gradient_focal_y);
        add((quint64)f.gradient_stops.size());
        for (const auto &stop : f.gradient_stops) {
            add((quint32)stop.color); add(stop.position); add(stop.opacity);
        }
    };
    auto add_stroke = [&](const RichTextStroke &stroke) {
        add(stroke.enabled); add(stroke.width); add(stroke.opacity);
        add(stroke.on_front); add(stroke.alignment); add(stroke.antialias);
        add(stroke.join_style); add_fill(stroke.fill);
    };
    auto add_char_format = [&](const RichTextCharFormat &f) {
        add(QString::fromStdString(f.font_family)); add(QString::fromStdString(f.font_style));
        add(f.font_size); add(f.bold); add(f.italic); add(f.underline); add(f.strikethrough);
        add(f.kerning); add(f.kerning_mode); add(f.manual_kerning); add(f.tracking); add(f.word_spacing);
        add(f.scale_x); add(f.scale_y); add(f.baseline_shift); add(caps_keyed_text_style(f.text_style));
        add(f.ligatures); add(f.stylistic_alternates); add(f.fractions); add(f.opentype_features);
        add(QString::fromStdString(f.language)); add_fill(f.fill); add_stroke(f.stroke);
    };
    auto add_paragraph_format = [&](const RichTextParagraphFormat &f) {
        add(f.align_h); add(f.align_v); add(f.indent_left); add(f.indent_right);
        add(f.indent_first_line); add(f.line_spacing); add(f.space_before);
        add(f.space_after); add(f.hyphenate);
    };
    auto add_char_format_masked = [&](const RichTextCharFormat &f, uint32_t mask) {
        mask &= RichTextCharAll;
        if (mask & RichTextCharFontFamily) add(QString::fromStdString(f.font_family));
        if (mask & RichTextCharFontStyle) add(QString::fromStdString(f.font_style));
        if (mask & RichTextCharFontSize) add(f.font_size);
        if (mask & RichTextCharBold) add(f.bold);
        if (mask & RichTextCharItalic) add(f.italic);
        if (mask & RichTextCharUnderline) add(f.underline);
        if (mask & RichTextCharStrikethrough) add(f.strikethrough);
        if (mask & RichTextCharKerning) {
            add(f.kerning); add(f.kerning_mode); add(f.manual_kerning);
        }
        if (mask & RichTextCharTracking) add(f.tracking);
        if (mask & RichTextCharWordSpacing) add(f.word_spacing);
        if (mask & RichTextCharScaleX) add(f.scale_x);
        if (mask & RichTextCharScaleY) add(f.scale_y);
        if (mask & RichTextCharBaselineShift) add(f.baseline_shift);
        if (mask & RichTextCharFillColor) add_fill(f.fill);
        if (mask & RichTextCharTextStyle) add(caps_keyed_text_style(f.text_style));
        if (mask & RichTextCharLigatures) add(f.ligatures);
        if (mask & RichTextCharStylisticAlternates) add(f.stylistic_alternates);
        if (mask & RichTextCharFractions) add(f.fractions);
        if (mask & RichTextCharOpenTypeFeatures) add(f.opentype_features);
        if (mask & RichTextCharLanguage) add(QString::fromStdString(f.language));
        if (mask & RichTextCharStroke) add_stroke(f.stroke);
    };
    auto add_paragraph_format_masked = [&](const RichTextParagraphFormat &f,
                                           uint32_t mask) {
        mask &= RichTextParagraphAll;
        if (mask & RichTextParagraphAlignH) add(f.align_h);
        if (mask & RichTextParagraphAlignV) add(f.align_v);
        if (mask & RichTextParagraphIndentLeft) add(f.indent_left);
        if (mask & RichTextParagraphIndentRight) add(f.indent_right);
        if (mask & RichTextParagraphIndentFirstLine) add(f.indent_first_line);
        if (mask & RichTextParagraphLineSpacing) add(f.line_spacing);
        if (mask & RichTextParagraphSpaceBefore) add(f.space_before);
        if (mask & RichTextParagraphSpaceAfter) add(f.space_after);
        if (mask & RichTextParagraphHyphenate) add(f.hyphenate);
    };
    auto add_anim = [&](const AnimatedProperty &p) {
        auto write_key = [&](const auto &k) {
            add(k.time); add(k.value); add((int)k.easing); add(k.cx1); add(k.cy1); add(k.cx2); add(k.cy2);
            add((int)k.temporal_mode); add(k.incoming_influence); add(k.outgoing_influence);
            add(k.incoming_speed); add(k.outgoing_speed); add(k.temporal_tangents_linked);
            add(k.temporal_velocity_explicit);
        };
        if (!slices) {
            add(p.static_value); add((quint64)p.keyframes.size());
            for (const auto &k : p.keyframes) write_key(k);
            return;
        }
        if (p.keyframes.empty()) {
            add((quint8)'H'); add(p.static_value);
            return;
        }
        fxm::cache_signature::Track track;
        for (const auto &k : p.keyframes) {
            track.times.push_back(k.time);
            track.keys.push_back(capture([&]() { write_key(k); }));
            track.values.push_back(capture([&]() { add(k.value); }));
            track.reach.push_back(
                k.temporal_velocity_explicit &&
                k.temporal_mode == TemporalInterpolationMode::AutoBezier ? 1 : 0);
        }
        record(std::move(track));
    };
    auto add_discrete = [&](const AnimatedDiscreteProperty &p) {
        auto write_key = [&](const auto &k) {
            add(k.time);
            add(QString::fromStdString(k.value));
        };
        if (!slices) {
            add(QString::fromStdString(p.static_value));
            add((quint64)p.keyframes.size());
            for (const auto &k : p.keyframes) write_key(k);
            return;
        }
        if (p.keyframes.empty()) {
            add((quint8)'H'); add(QString::fromStdString(p.static_value));
            return;
        }
        fxm::cache_signature::Track track;
        track.discrete = true;
        track.fallback = capture([&]() { add(QString::fromStdString(p.static_value)); });
        for (const auto &k : p.keyframes) {
            track.times.push_back(k.time);
            track.keys.push_back(capture([&]() { write_key(k); }));
            track.values.push_back(capture([&]() { add(QString::fromStdString(k.value)); }));
        }
        record(std::move(track));
    };
    auto add_anim_vec = [&](const auto &p) {
        auto write_value = [&](const auto &value) {
            add(value.x); add(value.y); add(value.z);
        };
        auto write_key = [&](const auto &k) {
            add(k.time); write_value(k.value);
            add((int)k.easing); add(k.cx1); add(k.cy1); add(k.cx2); add(k.cy2);
            add((int)k.temporal_mode); add(k.incoming_influence); add(k.outgoing_influence);
            add(k.incoming_speed); add(k.outgoing_speed); add(k.temporal_tangents_linked);
            add(k.temporal_velocity_explicit);
            add(k.incoming_tangent.x); add(k.incoming_tangent.y); add(k.incoming_tangent.z);
            add(k.outgoing_tangent.x); add(k.outgoing_tangent.y); add(k.outgoing_tangent.z);
            add((int)k.spatial_mode); add(k.spatial_tangents_linked);
            add(k.rove_across_time);
        };
        if (!slices) {
            write_value(p.static_value);
            add((quint64)p.keyframes.size());
            for (const auto &k : p.keyframes) write_key(k);
            return;
        }
        if (p.keyframes.empty()) {
            add((quint8)'H'); write_value(p.static_value);
            return;
        }
        fxm::cache_signature::Track track;
        for (const auto &k : p.keyframes) {
            track.whole = track.whole || k.rove_across_time;
            track.times.push_back(k.time);
            track.keys.push_back(capture([&]() { write_key(k); }));
            track.values.push_back(capture([&]() { write_value(k.value); }));
            track.reach.push_back(
                k.temporal_velocity_explicit &&
                k.temporal_mode == TemporalInterpolationMode::AutoBezier ? 2
                : k.spatial_mode == SpatialInterpolationMode::AutoBezier ? 1 : 0);
        }
        record(std::move(track));
    };
    auto add_anim_vec2 = [&](const AnimatedVec2Property &p) { add_anim_vec(p); };
    auto add_anim_vec3 = [&](const AnimatedVec3Property &p) { add_anim_vec(p); };
    auto add_gradient_stops = [&](const std::vector<GradientStop> &stops) {
        add((quint64)stops.size());
        for (const auto &stop : stops) { add((quint32)stop.color); add(stop.position); add(stop.opacity); }
    };
    auto add_effect = [&](const LayerEffect &e) {
        add(QString::fromStdString(e.extension_id));
        add(e.extension_schema_version);
        add(QString::fromStdString(e.extension_parameters_json));
        add(QString::fromStdString(e.extension_keyframes_json));
        add((int)e.type); add(e.enabled); add(e.brightness); add(e.contrast); add(e.saturation);
        add((quint32)e.tint_color); add(e.tint_amount); add((quint32)e.effect_color);
        add(e.effect_opacity); add(e.effect_size); add(e.effect_distance); add(e.effect_angle);
        add(e.effect_spread); add(e.effect_falloff); add(e.effect_blur_type); add(e.effect_samples);
        add(e.effect_centered); add(e.effect_outside_hard_alpha); add(e.effect_outside_hard_alpha_invert); add(e.affect_layers_behind); add(e.affect_layers_behind_invert); add((int)e.blend_mode);
        add(e.effect_profile); add(e.effect_animated); add(e.effect_monochrome);
        add(e.effect_invert); add(e.effect_seed); add(e.effect_amount);
        add(e.effect_scale); add(e.effect_softness); add(e.effect_roundness);
        add(e.effect_speed); add(e.effect_center_x); add(e.effect_center_y);
        add(e.effect_complexity); add(e.effect_evolution);
        add(e.effect_affect_alpha); add(e.effect_clamp_output);
        add(e.effect_temporal_stability);
        add((quint32)e.effect_secondary_color);
        add(e.effect_fill_type); add(e.effect_join_style);
        add(e.effect_on_front); add(e.effect_antialias); add(e.effect_owned_style_loaded);
        add((quint32)e.effect_stroke_color); add(e.effect_stroke_width); add(e.effect_stroke_opacity);
        add(e.effect_trim_start); add(e.effect_trim_end); add(e.effect_trim_offset);
        add(e.effect_trim_multiple_shapes);
        add(e.effect_padding_left); add(e.effect_padding_right); add(e.effect_padding_top); add(e.effect_padding_bottom);
        add(e.effect_corner_radius_tl); add(e.effect_corner_radius_tr); add(e.effect_corner_radius_br); add(e.effect_corner_radius_bl);
        add(e.effect_corner_type); add(e.effect_gradient_type); add(e.effect_gradient_spread);
        add((quint32)e.effect_gradient_start_color);
        add((quint32)e.effect_gradient_end_color); add(e.effect_gradient_start_pos); add(e.effect_gradient_end_pos);
        add(e.effect_gradient_start_opacity); add(e.effect_gradient_end_opacity); add(e.effect_gradient_opacity);
        add(e.effect_gradient_angle); add(e.effect_gradient_center_x); add(e.effect_gradient_center_y);
        add(e.effect_gradient_scale); add(e.effect_gradient_focal_x); add(e.effect_gradient_focal_y);
        add_gradient_stops(e.effect_gradient_stops);
        add(e.effect_stroke_fill_type);
        {
            const EffectStrokeGradient &g = e.effect_stroke_gradient;
            add(g.effect_gradient_type); add(g.effect_gradient_spread);
            add((quint32)g.effect_gradient_start_color); add((quint32)g.effect_gradient_end_color);
            add(g.effect_gradient_start_pos); add(g.effect_gradient_end_pos);
            add(g.effect_gradient_start_opacity); add(g.effect_gradient_end_opacity);
            add(g.effect_gradient_opacity); add(g.effect_gradient_angle);
            add(g.effect_gradient_center_x); add(g.effect_gradient_center_y);
            add(g.effect_gradient_scale); add(g.effect_gradient_focal_x); add(g.effect_gradient_focal_y);
            add_gradient_stops(g.effect_gradient_stops);
        }
        add_anim(e.enabled_prop); add_anim(e.brightness_prop); add_anim(e.contrast_prop);
        add_anim(e.saturation_prop); add_anim(e.opacity_prop); add_anim(e.size_prop);
        add_anim(e.distance_prop); add_anim(e.angle_prop); add_anim(e.spread_prop);
        add_anim(e.falloff_prop);
        add_anim(e.amount_prop); add_anim(e.scale_prop); add_anim(e.softness_prop);
        add_anim(e.roundness_prop); add_anim(e.speed_prop); add_anim(e.center_x_prop);
        add_anim(e.center_y_prop); add_anim(e.complexity_prop); add_anim(e.evolution_prop);
        add_anim(e.stroke_width_prop);
        add_anim(e.stroke_opacity_prop); add_anim(e.trim_start_prop); add_anim(e.trim_end_prop);
        add_anim(e.trim_offset_prop);
        add_anim(e.padding_left_prop); add_anim(e.padding_right_prop);
        add_anim(e.padding_top_prop); add_anim(e.padding_bottom_prop); add_anim(e.corner_radius_tl_prop);
        add_anim(e.corner_radius_tr_prop); add_anim(e.corner_radius_br_prop); add_anim(e.corner_radius_bl_prop);
        add_anim(e.gradient_start_pos_prop); add_anim(e.gradient_end_pos_prop);
        add_anim(e.gradient_start_opacity_prop); add_anim(e.gradient_end_opacity_prop);
        add_anim(e.gradient_angle_prop); add_anim(e.gradient_center_x_prop);
        add_anim(e.gradient_center_y_prop); add_anim(e.gradient_scale_prop);
        add_anim(e.gradient_focal_x_prop); add_anim(e.gradient_focal_y_prop);
        add_anim(e.gradient_opacity_prop);
        add_anim(e.gradient_start_color_a); add_anim(e.gradient_start_color_r);
        add_anim(e.gradient_start_color_g); add_anim(e.gradient_start_color_b);
        add_anim(e.gradient_end_color_a); add_anim(e.gradient_end_color_r);
        add_anim(e.gradient_end_color_g); add_anim(e.gradient_end_color_b);
        add_anim(e.color_a); add_anim(e.color_r); add_anim(e.color_g); add_anim(e.color_b);
        add_anim(e.stroke_color_a); add_anim(e.stroke_color_r); add_anim(e.stroke_color_g); add_anim(e.stroke_color_b);
        add_anim(e.secondary_color_a); add_anim(e.secondary_color_r);
        add_anim(e.secondary_color_g); add_anim(e.secondary_color_b);
    };
    auto add_rich_text = [&](const RichTextDocument &rt) {
        add(rt.version); add(QString::fromStdString(rt.plain_text));
        add_char_format(rt.default_format); add_paragraph_format(rt.default_paragraph_format);
        /* Caret/typing format affects only future input, not the pixels of the
         * current document. Keeping it in the visual hash created duplicate
         * cache generations when the cursor moved or selection changed. */
        add((quint64)rt.blocks.size());
        for (const auto &block : rt.blocks) {
            add((quint64)block.start); add((quint64)block.length); add(block.mask);
            add_paragraph_format_masked(block.format, block.mask);
        }
        add((quint64)rt.ranges.size());
        for (const auto &r : rt.ranges) {
            add((quint64)r.start); add((quint64)r.length); add(r.mask);
            add_char_format_masked(r.format, r.mask);
        }
        add(rt.auto_style_enabled); add(QString::fromStdString(rt.auto_default_style_preset_id));
        add(rt.auto_default_style_cached_mask);
        add_char_format_masked(rt.auto_default_style_cached_format,
                               rt.auto_default_style_cached_mask);
        add((quint64)rt.auto_style_rules.size());
        for (const auto &rule : rt.auto_style_rules) {
            add(rule.enabled); add(QString::fromStdString(rule.style_preset_id));
            add(QString::fromStdString(rule.rule_id));
            /* display_name is editor metadata; rule_id remains because rule
             * exclusion references can affect the applied visual result. */
            add(QString::fromStdString(rule.conflict_mode)); add(QString::fromStdString(rule.match_mode));
            add(rule.stop_processing); add(rule.require_stop_match);
            add(rule.override_manual_formatting);
            add(rule.include_start_marker); add(rule.include_end_marker);
            add((quint64)rule.excludes_rule_ids.size());
            for (const auto &excluded_id : rule.excludes_rule_ids) add(QString::fromStdString(excluded_id));
            add(QString::fromStdString(rule.start_condition)); add(QString::fromStdString(rule.end_condition));
            add((quint64)rule.start_offset); add((quint64)rule.end_offset);
            add(QString::fromStdString(rule.condition_type));
            add((quint64)rule.start); add((quint64)rule.length);
            add(QString::fromStdString(rule.start_custom_chars)); add(QString::fromStdString(rule.end_custom_chars));
            add(rule.cached_mask);
            add_char_format_masked(rule.cached_format, rule.cached_mask);
        }
    };
    const TitleDynamicLayerAnalysis cache_analysis = analyze_title_dynamic_layers(title);
    if (cache_analysis.has_cacheable_prefix) {
        /* Keep partial-prefix payloads distinct from legacy/full-frame cache
         * entries even when the visible title content is otherwise identical. */
        add(QStringLiteral("partial-prefix-cache-v1"));
        add((quint64)cache_analysis.first_dynamic_layer);
    }

    /* Content hash intentionally tracks rendered pixels only. Title id/name are
     * metadata and must not force a prerender rebuild when the visible output
     * did not change. The title id is already part of CacheFrameKey. */
    add(title.width);
    add(title.height);
    add((int)title.graphic_type);
    if (title.graphic_type == TitleGraphicType::Stinger)
        add((int)title.stinger_switch_mode);
    /* Playback controls choose which frame is shown, not what it looks like,
     * except while cue persistence samples a time derived from them. */
    if (!slices || (title.cue_background_persistence &&
                    title.cue_persistence_transition &&
                    title.current_cue_row >= 0 && !title.live_text_rows.empty())) {
        add(title.duration);
        add(title.loop_start);
        add(title.loop_end);
        add(title.pause_time);
        add(title.playback_mode);
        add(title.loop_type);
        add(title.cue_end_behavior);
    }
    add(title.cue_background_persistence);
    add(title.cue_text_persistence);
    add(title.cue_persistence_transition);

    /* Cache keys describe rendered pixels, not the editable cue-list model.
     * titleWithCueApplied()/apply_live_text_row() already copy the active cue
     * text into the exposed layers before a frame is hashed. Hashing the full
     * live_text_rows vector (and the numeric row indices) made an unrelated
     * add/remove/reorder operation change every existing cue key, forcing all
     * previously rendered rows and transition variants to render again.
     *
     * The renderer only needs to know whether a current cue exists and whether
     * the cue list is non-empty for Background Persistence. The exact row
     * number and pending row are playback-control state and do not alter pixels.
     */
    add(title.current_cue_row >= 0);
    add(!title.live_text_rows.empty());
    add((quint64)title.cue_persistent_text_columns.size());
    for (bool persistent_col : title.cue_persistent_text_columns) add(persistent_col);
    add((quint32)title.bg_color);
    add_discrete(title.active_camera);
    add(title.lighting_enabled);
    add(title.default_light_enabled);
    add(title.environment_enabled);
    add(QString::fromStdString(title.environment_path));
    add(title.environment_rotation);
    add((quint32)title.environment_color);
    add(title.environment_intensity);
    add(title.environment_exposure);
    add(TitlePreferences::shadow_map_size_px());
    add(TitlePreferences::depth_supersample_factor());
    add(TitlePreferences::mesh_simplification_level());
    add(TitlePreferences::ambient_occlusion_enabled());
    add(TitlePreferences::ambient_occlusion_intensity_percent());
    add(TitlePreferences::ambient_occlusion_radius_px());
    add(TitlePreferences::planar_reflections_enabled());
    add(TitlePreferences::screen_space_reflections_enabled());
    if (!TitlePreferences::ray_tracing_enabled())
        add(QStringLiteral("no-ray-tracing"));
    if (TitlePreferences::ray_reconstruction_enabled())
        add(QStringLiteral("ray-reconstruction"));
    if (const int upscaler = TitlePreferences::ray_upscaler())
        add(QStringLiteral("ray-upscaler-%1-%2").arg(upscaler).arg(TitlePreferences::ray_upscale_quality()));
    add((quint64)title.lights.size());
    for (const TitleLight &light : title.lights) {
        add(QString::fromStdString(light.id));
        add((int)light.type); add(light.enabled);
        add_anim_vec3(light.position); add_anim_vec3(light.target);
        add_anim(light.color_a); add_anim(light.color_r);
        add_anim(light.color_g); add_anim(light.color_b);
        add_anim(light.intensity); add_anim(light.source_size);
        add((int)light.falloff);
        add_anim(light.falloff_distance);
        add_anim(light.cone_angle); add_anim(light.cone_feather);
        add(quint64(light.ies ? light.ies->id : 0)); add_anim(light.ies_rotation);
        add(light.casts_shadows); add_anim(light.shadow_darkness);
        add_anim(light.shadow_softness); add_anim(light.shadow_bias);
    }
    add((quint64)title.cameras.size());
    for (const TitleCamera &camera : title.cameras) {
        add(QString::fromStdString(camera.id));
        add(camera.use_canvas_default);
        add_anim(camera.position_x); add_anim(camera.position_y); add_anim(camera.position_z);
        add(camera.position_3d_path_enabled);
        if (camera.position_3d_path_enabled)
            add_anim_vec3(camera.position_3d);
        add_anim(camera.target_x); add_anim(camera.target_y); add_anim(camera.target_z);
        add(camera.target_3d_path_enabled);
        if (camera.target_3d_path_enabled)
            add_anim_vec3(camera.target_3d);
        add_anim(camera.orientation_x); add_anim(camera.orientation_y); add_anim(camera.orientation_z);
        add_anim(camera.rotation_x); add_anim(camera.rotation_y); add_anim(camera.rotation_z);
        add_anim(camera.focal_length); add_anim(camera.field_of_view); add_anim(camera.zoom);
        add_anim(camera.near_clip); add_anim(camera.far_clip); add_anim(camera.projection_mode);
    }
    if (!slices)
        add((quint64)title.layers.size());
    const qsizetype global_size = bytes.size();
    const size_t global_track_count = tracks.size();
    struct LayerSpan {
        const Layer *layer;
        qsizetype begin, end;
        size_t first_track, end_track;
        bool asset_clock;
    };
    std::vector<LayerSpan> spans;
    for (const auto &layer : title.layers) {
        if (!layer) continue;
        const qsizetype layer_begin = bytes.size();
        const size_t layer_first_track = tracks.size();
        const bool asset_clock = layer->type == LayerType::Asset ||
            !layer->asset_owner_id.empty() ||
            fxm::asset_runtime::layer_uses_independent_playback(*layer);
        title_clock = false;
        whole_tracks = asset_clock;
        add(QString::fromStdString(layer->id));
        add((int)layer->type);
        if (layer->type == LayerType::TransitionInput)
            add(layer->transition_input_slot);
        add(layer->visible);
        add(QString::fromStdString(layer->parent_id));
        add(QString::fromStdString(layer->transform_parent_id));
        add(layer->parent_bind_enabled);
        if (layer->parent_bind_enabled)
            for (double value : layer->parent_bind_matrix) add(value);
        add(QString::fromStdString(layer->asset_title_id));
        add(QString::fromStdString(layer->asset_owner_id));
        add(QString::fromStdString(layer->asset_source_layer_id));
        add(layer->asset_animated);
        add(layer->asset_playback_mode);
        add(layer->asset_playback_offset);
        add(layer->asset_duration);
        add(layer->asset_source_playback_mode);
        add(layer->asset_source_loop_type);
        add(layer->asset_source_loop_start);
        add(layer->asset_source_loop_end);
        add(layer->asset_source_pause_time);
        add(layer->asset_pause_duration);
        add(layer->asset_loop_count);
        add(layer->asset_loop);
        add(layer->asset_start_on_show);
        add(QString::fromStdString(layer->mask_source_id));
        add((int)layer->mask_mode);
        add((int)layer->matte_visibility_mode);
        add((int)layer->blend_mode);
        add(layer->use_as_scene_mask);
        add(layer->effect_stack_respects_masks);
        add(layer->expose_text);
        add(layer->ignore_persistence);
        if (!slices) {
            add(layer->in_time);
            add(layer->out_time);
        }

        add((int)layer->dimension_mode);
        add((int)layer->transform_axis_space);
        add_discrete(layer->camera_assignment);
        add((int)layer->depth_mode);
        add(layer->depth_test); add(layer->write_to_depth);
        add(layer->double_sided); add(layer->backface_culling);
        add(layer->geometry_extrusion_enabled);
        add_anim(layer->geometry_extrusion_depth);
        add_anim(layer->geometry_bevel_depth);
        add(layer->geometry_bevel_segments);
        add(layer->geometry_bevel_front); add(layer->geometry_bevel_back);
        add(layer->geometry_bevel_curvature);
        add(layer->geometry_bevel_width_percent);
        add(layer->geometry_bevel_chisel); add(layer->material_shade_type);
        add(layer->geometry_bake_ambient_occlusion);
        add(QString::fromStdString(layer->baked_ambient_occlusion ? layer->baked_ambient_occlusion->signature : std::string()));
        add(layer->geometry_bevel_enabled);
        add(layer->geometry_bevel_custom);
        add(layer->geometry_bevel_sample_straight);
        add(layer->geometry_bevel_sample_even);
        for (const BevelCurvePoint &point : layer->geometry_bevel_curve) {
            add(point.x); add(point.y); add(point.smooth);
        }
        add(layer->geometry_extrusion_direction);
        add(layer->geometry_facet_angle);
        if (layer->type == LayerType::Object3D) {
            add((int)layer->object3d_primitive);
            add(layer->object3d_segments);
            add(layer->object3d_torus_thickness);
            add(layer->object3d_axis);
            add(layer->object3d_arc_angle);
            add(QString::fromStdString(layer->object3d_model_path));
            add(QString::fromStdString(layer->object3d_model_object));
            add(layer->material_emissive_scene);
        }
        add(layer->material_self_shadow);
        add(layer->material_alpha_shadows);
        add(layer->material_planar_reflector);
        add(layer->material_normal_strength);
        for (const std::string *map : {&layer->material_diffuse_map,
                 &layer->material_specular_map,
                 &layer->material_metallic_map, &layer->material_roughness_map,
                 &layer->material_normal_map,
                 &layer->material_emissive_map,
                 &layer->material_emissive_strength_map}) {
            add(QString::fromStdString(*map));
            if (!map->empty()) {
                const QFileInfo map_info(QString::fromStdString(*map));
                add(map_info.exists()); add(map_info.size());
                add(map_info.lastModified().toMSecsSinceEpoch());
            }
        }
        for (const ObjectMaterialEdit &edit : layer->object3d_material_edits) {
            add(QString::fromStdString(edit.key()));
            for (const auto *map : edit.maps()) {
                if (!*map || (*map)->empty())
                    continue;
                const QFileInfo map_info(QString::fromStdString(**map));
                add(map_info.exists()); add(map_info.size());
                add(map_info.lastModified().toMSecsSinceEpoch());
            }
        }
        add(layer->material_accepts_lights);
        add(layer->material_casts_shadows);
        add(layer->material_accepts_shadows);
        add_anim(layer->material_specular);
        add_anim(layer->material_metallic); add_anim(layer->material_roughness);
        add_anim(layer->material_alpha); add_anim(layer->material_ior);
        add_anim(layer->material_emissive_color_a);
        add_anim(layer->material_emissive_color_r);
        add_anim(layer->material_emissive_color_g);
        add_anim(layer->material_emissive_color_b);
        add_anim(layer->material_emissive_intensity);
        if (layer->type == LayerType::Light) {
            const TitleLight &light = layer->light;
            title_clock = true; // lights are sampled on the title clock
            add((int)light.type); add(light.enabled); add_anim_vec3(light.position); add_anim_vec3(light.target);
            add_anim(light.color_a); add_anim(light.color_r); add_anim(light.color_g); add_anim(light.color_b);
            add_anim(light.intensity); add_anim(light.source_size);
            add((int)light.falloff); add_anim(light.falloff_distance);
            add_anim(light.cone_angle); add_anim(light.cone_feather); add(light.casts_shadows);
            add(quint64(light.ies ? light.ies->id : 0)); add_anim(light.ies_rotation);
            add_anim(light.shadow_darkness); add_anim(light.shadow_softness); add_anim(light.shadow_bias);
            title_clock = false;
        }
        add_anim_vec2(layer->position);
        add_anim(layer->position_z);
        add(layer->position_3d_path_enabled);
        if (layer->position_3d_path_enabled)
            add_anim_vec3(layer->position_3d);
        add_anim_vec2(layer->scale);
        add_anim(layer->scale_z);
        add_anim(layer->rotation);
        add_anim(layer->rotation_x); add_anim(layer->rotation_y);
        add_anim(layer->anchor_z);
        add_anim(layer->orientation_x); add_anim(layer->orientation_y);
        add_anim(layer->orientation_z);
        add(layer->transform_quad_tl_x); add(layer->transform_quad_tl_y);
        add(layer->transform_quad_tr_x); add(layer->transform_quad_tr_y);
        add(layer->transform_quad_br_x); add(layer->transform_quad_br_y);
        add(layer->transform_quad_bl_x); add(layer->transform_quad_bl_y);
        add_anim(layer->opacity);
        add_anim_vec2(layer->size);
        add_anim_vec2(layer->image_size);
        add(layer->origin_x); add(layer->origin_y); add_anim_vec2(layer->origin_prop);

        add(QString::fromStdString(layer->text_content));
        add_rich_text(layer->rich_text);
        add((quint64)layer->external_bindings.size());
        for (const auto &binding : layer->external_bindings) {
            add(binding.enabled);
            add(QString::fromStdString(binding.property_path));
            add(QString::fromStdString(binding.source_id));
            add(QString::fromStdString(binding.field_path));
            add(QString::fromStdString(binding.formatter));
            add(binding.has_fallback_value);
            if (binding.has_fallback_value)
                add(QString::fromStdString(
                    external_data_value_to_string(binding.fallback_value)));
        }
        if (layer_has_external_binding(*layer, ExternalPropertyPaths::TextContent))
            add(QString::fromStdString(effective_external_string(
                *layer, ExternalPropertyPaths::TextContent, layer->text_content)));
        if (layer->type == LayerType::Chart) {
            add((int)layer->chart_type);
            add((int)layer->chart_data_mode);
            add(QString::fromStdString(layer->chart_binding.source_id));
            add(QString::fromStdString(layer->chart_binding.table_path));
            add(QString::fromStdString(layer->chart_binding.category_field));
            add(QString::fromStdString(layer->chart_binding.series_field));
            add(QString::fromStdString(layer->chart_binding.secondary_value_field));
            add(QString::fromStdString(layer->chart_binding.metadata_field));
            add(QString::fromStdString(layer->chart_binding.color_field));
            add(layer->chart_binding.start_row); add(layer->chart_binding.maximum_rows);
            add(layer->chart_binding.ignore_empty_rows);
            add((quint64)layer->chart_series.size());
            for (const ChartSeries &series : layer->chart_series) {
                add(QString::fromStdString(series.id)); add(QString::fromStdString(series.name));
                add(QString::fromStdString(series.value_field));
                add(QString::fromStdString(series.secondary_value_field));
                add(QString::fromStdString(series.metadata_field));
                add((quint32)series.color); add((quint32)series.fill_color);
                add(series.visible); add(series.fill_enabled); add(series.outline_enabled);
                add(series.line_thickness);
            }
            add((quint64)layer->chart_values.size());
            for (const ChartValue &value : layer->chart_values) {
                add(QString::fromStdString(value.id));
                add(QString::fromStdString(value.category));
                add(QString::fromStdString(value.series_id));
                add(value.value); add(value.secondary_value);
                add(value.has_secondary_value);
                add(QString::fromStdString(value.metadata));
                add(value.color_override); add((quint32)value.color);
                add(value.expose_in_dock); add(value.expose_label);
                add(value.expose_color);
            }
            add(layer->chart_pie_bevel_whole); add((int)layer->chart_auto_arrange);
            add((int)layer->chart_animation_style); add(layer->chart_animation_duration);
            add(layer->chart_animation_delay); add(layer->chart_animation_stagger);
            add(layer->chart_background_enabled); add(layer->chart_grid_enabled);
            add(layer->chart_axes_enabled); add(layer->chart_axis_labels_enabled);
            add(layer->chart_data_labels_enabled); add(layer->chart_legend_enabled);
            add(layer->chart_fill_enabled); add(layer->chart_outline_enabled);
            add(layer->chart_smooth_lines);
            add((quint32)layer->chart_background_color); add((quint32)layer->chart_grid_color);
            add((quint32)layer->chart_axis_color); add((quint32)layer->chart_label_color);
            add(QString::fromStdString(layer->chart_font_family));
            add(QString::fromStdString(layer->chart_number_prefix));
            add(QString::fromStdString(layer->chart_number_suffix));
            add(layer->chart_thousands_separator); add(layer->chart_decimal_precision);
            add(layer->chart_data_transition_seconds);
            add_anim(layer->chart_animation_progress); add_anim(layer->chart_reveal_progress);
            add_anim(layer->chart_value_transition); add_anim(layer->chart_label_opacity);
            add_anim(layer->chart_element_opacity); add_anim(layer->chart_font_size);
            add_anim(layer->chart_line_thickness); add_anim(layer->chart_bar_width);
            add_anim(layer->chart_bar_spacing); add_anim(layer->chart_corner_radius);
            add_anim(layer->chart_padding); add_anim(layer->chart_margin_left);
            add_anim(layer->chart_margin_top); add_anim(layer->chart_margin_right);
            add_anim(layer->chart_margin_bottom);
            add(QString::fromStdString(fxm::chart::data_fingerprint(*layer)));
        }
        add(QString::fromStdString(layer->clock_format));
        add(QString::fromStdString(layer->clock_locale));
        add(layer->ticker_style); add(layer->ticker_speed); add(layer->ticker_line_hold); add(layer->ticker_direction);
        add(layer->ticker_playback_mode);
        add(layer->ticker_completion);
        add_anim(layer->ticker_completion_prop);
        add(QString::fromStdString(layer->font_family)); add(QString::fromStdString(layer->font_style));
        add(layer->font_size); add_anim(layer->font_size_prop);
        add(layer->font_bold); add(layer->font_italic); add(layer->font_kerning);
        add(layer->kerning_mode); add(layer->manual_kerning); add(layer->text_leading);
        add(layer->char_tracking); add_anim(layer->char_tracking_prop);
        add(layer->char_scale_x); add_anim(layer->char_scale_x_prop);
        add(layer->char_scale_y); add_anim(layer->char_scale_y_prop);
        add(layer->baseline_shift); add_anim(layer->baseline_shift_prop);
        add(caps_keyed_text_style(layer->text_style)); add(layer->text_underline); add(layer->text_strikethrough);
        add(layer->text_ligatures); add(layer->text_stylistic_alternates);
        add(layer->text_fractions); add(layer->text_opentype_features);
        add(layer->text_word_spacing);
        add(QString::fromStdString(layer->text_language));
        add(layer->text_overflow_mode); add(layer->text_fit_min_scale);
        add(QString::fromStdString(layer->text_path_layer_id));
        add(layer->text_path_start_offset); add(layer->text_path_first_margin);
        add(layer->text_path_last_margin); add(layer->text_path_baseline_offset);
        add(layer->text_path_glyph_spacing); add(layer->text_path_reverse);
        add(layer->text_path_below); add(layer->text_path_loop);
        add(layer->text_path_force_align); add(layer->text_path_effect);
        add(layer->text_box_width_to_text); add(layer->text_box_height_to_text);
        add(layer->max_text_box_width); add(layer->max_text_box_height);
        add(layer->max_text_box_width_overridden); add(layer->max_text_box_height_overridden);
        add((quint32)layer->text_color);
        add_anim(layer->text_color_a); add_anim(layer->text_color_r);
        add_anim(layer->text_color_g); add_anim(layer->text_color_b);

        add(layer->align_h); add(layer->align_v);
        add(layer->paragraph_indent_left); add_anim(layer->paragraph_indent_left_prop);
        add(layer->paragraph_indent_right); add_anim(layer->paragraph_indent_right_prop);
        add(layer->paragraph_indent_first_line); add_anim(layer->paragraph_indent_first_line_prop);
        add(layer->paragraph_space_before); add_anim(layer->paragraph_space_before_prop);
        add(layer->paragraph_space_after); add_anim(layer->paragraph_space_after_prop);
        add(layer->paragraph_hyphenate);

        add(layer->fill_type); add((quint32)layer->fill_color);
        add_anim(layer->fill_color_a); add_anim(layer->fill_color_r);
        add_anim(layer->fill_color_g); add_anim(layer->fill_color_b);
        add_anim(layer->stroke_color_a); add_anim(layer->stroke_color_r);
        add_anim(layer->stroke_color_g); add_anim(layer->stroke_color_b);
        add(layer->gradient_type); add(layer->gradient_spread);
        add((quint32)layer->gradient_start_color); add((quint32)layer->gradient_end_color);
        add(layer->gradient_start_pos); add(layer->gradient_end_pos);
        add(layer->gradient_start_opacity); add(layer->gradient_end_opacity); add(layer->gradient_opacity);
        add(layer->gradient_angle); add(layer->gradient_center_x); add(layer->gradient_center_y);
        add(layer->gradient_scale); add(layer->gradient_focal_x); add(layer->gradient_focal_y);
        add_gradient_stops(layer->gradient_stops);

        add(layer->outline_enabled); add(layer->stroke_fill_type); add((quint32)layer->stroke_color);
        add(layer->stroke_width); add(layer->outline_opacity); add(layer->outline_join_style);
        add_anim(layer->stroke_width_prop);
        add(layer->outline_on_front); add(layer->outline_alignment); add(layer->outline_antialias);
        add(layer->stroke_gradient_type); add(layer->stroke_gradient_spread);
        add((quint32)layer->stroke_gradient_start_color); add((quint32)layer->stroke_gradient_end_color);
        add(layer->stroke_gradient_start_pos); add(layer->stroke_gradient_end_pos);
        add(layer->stroke_gradient_start_opacity); add(layer->stroke_gradient_end_opacity);
        add(layer->stroke_gradient_opacity); add(layer->stroke_gradient_angle);
        add(layer->stroke_gradient_center_x); add(layer->stroke_gradient_center_y);
        add(layer->stroke_gradient_scale); add(layer->stroke_gradient_focal_x); add(layer->stroke_gradient_focal_y);
        add_gradient_stops(layer->stroke_gradient_stops);
        add(layer->stroke_offset); add_anim(layer->stroke_offset_prop);

        add(layer->background_enabled); add_anim(layer->background_enabled_prop);
        add((quint32)layer->background_color); add(layer->background_opacity);
        add_anim(layer->background_opacity_prop);
        add(layer->background_padding_x); add_anim(layer->background_padding_x_prop);
        add(layer->background_padding_y); add_anim(layer->background_padding_y_prop);
        add(layer->background_padding_left); add_anim(layer->background_padding_left_prop);
        add(layer->background_padding_right); add_anim(layer->background_padding_right_prop);
        add(layer->background_padding_top); add_anim(layer->background_padding_top_prop);
        add(layer->background_padding_bottom); add_anim(layer->background_padding_bottom_prop);
        add(layer->background_corner_radius); add_anim(layer->background_corner_radius_prop);
        add(layer->background_corner_radius_tl); add_anim(layer->background_corner_radius_tl_prop);
        add(layer->background_corner_radius_tr); add_anim(layer->background_corner_radius_tr_prop);
        add(layer->background_corner_radius_br); add_anim(layer->background_corner_radius_br_prop);
        add(layer->background_corner_radius_bl); add_anim(layer->background_corner_radius_bl_prop);
        add((int)layer->background_corner_type); add(layer->background_fill_type);
        add((quint32)layer->background_stroke_color); add(layer->background_stroke_width);
        add(layer->background_stroke_opacity); add(layer->background_stroke_fill_type);
        add_anim(layer->background_stroke_width_prop); add_anim(layer->background_stroke_opacity_prop);
        add_anim(layer->background_color_a); add_anim(layer->background_color_r);
        add_anim(layer->background_color_g); add_anim(layer->background_color_b);
        add_anim(layer->background_stroke_color_a); add_anim(layer->background_stroke_color_r);
        add_anim(layer->background_stroke_color_g); add_anim(layer->background_stroke_color_b);
        add(layer->background_gradient_type); add(layer->background_gradient_spread);
        add((quint32)layer->background_gradient_start_color); add((quint32)layer->background_gradient_end_color);
        add(layer->background_gradient_start_pos); add(layer->background_gradient_end_pos);
        add(layer->background_gradient_start_opacity); add(layer->background_gradient_end_opacity);
        add(layer->background_gradient_opacity); add(layer->background_gradient_angle);
        add(layer->background_gradient_center_x); add(layer->background_gradient_center_y);
        add(layer->background_gradient_scale); add(layer->background_gradient_focal_x); add(layer->background_gradient_focal_y);
        add_gradient_stops(layer->background_gradient_stops);

        add((int)layer->shape_type); add(layer->rect_width); add(layer->rect_height);
        add(layer->path_closed); add((quint64)layer->path_points.size());
        for (const auto &point : layer->path_points) {
            add(point.x); add(point.y); add(point.in_x); add(point.in_y);
            add(point.out_x); add(point.out_y); add(point.has_in);
            add(point.has_out); add(point.smooth); add(point.starts_subpath);
            add(point.corner_radius);
        }
        add(layer->image_width); add(layer->image_height);
        add(layer->shape_points); add(layer->shape_sides);
        add(layer->shape_inner_radius); add(layer->shape_outer_radius); add(layer->shape_roundness);
        add(layer->shape_inner_roundness);
        add(layer->corner_radius); add(layer->corner_radius_tl); add(layer->corner_radius_tr);
        add(layer->corner_radius_br); add(layer->corner_radius_bl); add(layer->corner_bevel_roundness);
        add(layer->scale_stroke_with_shape); add(layer->scale_corners_with_shape);

        /* Legacy shadow fields are still consumed when older projects have not
         * yet been migrated into the stackable effects vector. */
        add(layer->shadow_enabled); add((quint32)layer->shadow_color);
        add(layer->shadow_opacity); add(layer->shadow_distance); add(layer->shadow_angle);
        add(layer->shadow_blur); add(layer->shadow_spread); add((int)layer->shadow_blur_type);
        add(layer->long_shadow_enabled); add((quint32)layer->long_shadow_color);
        add(layer->long_shadow_opacity); add(layer->long_shadow_length); add(layer->long_shadow_angle);
        add(layer->long_shadow_falloff); add((int)layer->long_shadow_blur_type); add(layer->long_shadow_blur);
        add_anim(layer->shadow_enabled_prop); add_anim(layer->shadow_opacity_prop);
        add_anim(layer->shadow_distance_prop); add_anim(layer->shadow_angle_prop);
        add_anim(layer->shadow_blur_prop); add_anim(layer->shadow_spread_prop);
        add_anim(layer->shadow_color_a); add_anim(layer->shadow_color_r);
        add_anim(layer->shadow_color_g); add_anim(layer->shadow_color_b);

        const QString image_path = QString::fromStdString(
            effective_external_string(*layer, ExternalPropertyPaths::ImagePath, layer->image_path));
        add(image_path); add((int)layer->scale_filter);
        add(layer->image_box_lock_aspect_ratio);
        add((int)layer->image_box_mode); add(layer->image_size_auto_fit);
        add(layer->image_crop_when_outside_box); add(layer->image_anchor_x); add(layer->image_anchor_y);
        if (!image_path.isEmpty()) {
            const QFileInfo image_info(image_path);
            add(image_info.exists());
            add(image_info.size());
            add(image_info.lastModified().toMSecsSinceEpoch());
        }

        add((quint64)layer->effects.size());
        for (const auto &effect : layer->effects) add_effect(effect);
        const quint64 enabled_transition_count = static_cast<quint64>(std::count_if(
            layer->transitions.begin(), layer->transitions.end(),
            [](const LayerTransition &transition) { return transition.enabled; }));
        add(enabled_transition_count);
        for (const auto &transition : layer->transitions) {
            if (!transition.enabled)
                continue;
            // IDs, preset names and display labels are editor metadata and do
            // not affect pixels. Hashing them invalidated every cached frame
            // after copy/paste or a simple rename.
            add((int)transition.kind); add((int)transition.type);
            add((int)transition.edge); add((int)transition.unit); add((int)transition.direction);
            add((int)transition.easing); add(transition.duration); add(transition.blur_amount);
            add(transition.scale_from); add(transition.offset); add(transition.stagger);
            add(transition.softness); add(transition.reverse_order);
            add(transition.chart_animate_labels); add(transition.chart_animate_grid);
            add(transition.blocks_columns); add(transition.blocks_rows);
            add(transition.random_seed); add(QString::fromStdString(transition.image_path));
            add(transition.image_channel); add(transition.invert); add(transition.clockwise);
            add(transition.center_x); add(transition.center_y); add(transition.rotation);
            add(transition.aspect); add(transition.profile);
            if (!transition.image_path.empty()) {
                const QFileInfo matte_info(QString::fromStdString(transition.image_path));
                add(matte_info.exists()); add(matte_info.size());
                add(matte_info.lastModified().toMSecsSinceEpoch());
            }
        }
        if (slices) {
            /* A layer's edges only matter to the extent that something is
             * timed against them; otherwise a trim changes just the frames it
             * adds or removes. */
            const bool timed_by_edges = asset_clock || enabled_transition_count > 0 ||
                layer->type == LayerType::Clock || layer->type == LayerType::Ticker ||
                layer->type == LayerType::Video || layer->type == LayerType::Chart;
            const bool timed_by_start = timed_by_edges ||
                std::any_of(layer->effects.begin(), layer->effects.end(),
                            [](const LayerEffect &effect) {
                                return effect_is_time_variant(effect) ||
                                       !effect.extension_keyframes_json.empty();
                            });
            if (timed_by_start)
                add(layer->in_time);
            if (timed_by_edges)
                add(layer->out_time);
            spans.push_back({layer.get(), layer_begin, bytes.size(),
                             layer_first_track, tracks.size(), asset_clock});
        }
    }
    /* Source proxy state, schema/development metadata and collapsed-dock UI
     * state are deliberately excluded: none of them changes rendered pixels,
     * so they must not invalidate the full-title visual cache. */
    if (slices) {
        auto take_chunk = [&](fxm::cache_signature::Chunk &chunk, qsizetype begin,
                              qsizetype end, size_t first_track, size_t end_track) {
            chunk.bytes = bytes.mid(begin, end - begin);
            chunk.tracks.reserve(end_track - first_track);
            for (size_t i = first_track; i < end_track; ++i)
                chunk.tracks.emplace_back(tracks[i].first - begin,
                                          std::move(tracks[i].second));
        };
        take_chunk(slices->global, 0, global_size, 0, global_track_count);
        slices->layers.reserve(spans.size());
        for (const LayerSpan &span : spans) {
            fxm::cache_signature::LayerChunk entry;
            take_chunk(entry.chunk, span.begin, span.end,
                       span.first_track, span.end_track);
            entry.in_time = span.layer->in_time;
            entry.out_time = span.layer->out_time;
            entry.visible = span.layer->visible;
            entry.always = span.asset_clock || span.layer->type == LayerType::Light;
            if (cache_layer_uses_cue_persistence(title, *span.layer))
                entry.hold_time = cache_cue_persistence_hold_time(title);
            if (std::any_of(span.layer->effects.begin(), span.layer->effects.end(),
                            [](const LayerEffect &effect) {
                                return effect.type == LayerEffectType::MotionBlur;
                            }))
                slices->margin = 1.0;
            slices->layers.push_back(std::move(entry));
        }
        /* Find references by looking for another layer's id anywhere in the
         * serialized data, which also covers effect parameters. */
        /* Index the ids by their encoded bytes and walk each chunk once, so
         * the cost grows with the data rather than with layers squared. */
        QHash<QByteArray, int> ids;
        QSet<qsizetype> id_sizes;
        for (size_t i = 0; i < spans.size(); ++i) {
            const QString id = QString::fromStdString(spans[i].layer->id);
            if (id.isEmpty())
                continue;
            const QByteArray encoded(reinterpret_cast<const char *>(id.utf16()),
                                     id.size() * qsizetype(sizeof(char16_t)));
            ids.insert(encoded, static_cast<int>(i));
            id_sizes.insert(encoded.size());
        }
        for (size_t i = 0; i < slices->layers.size(); ++i) {
            const QByteArray &data = slices->layers[i].chunk.bytes;
            std::vector<int> &references = slices->layers[i].references;
            for (qsizetype size : id_sizes) {
                for (qsizetype at = 0; at + size <= data.size(); ++at) {
                    const auto found = ids.constFind(
                        QByteArray::fromRawData(data.constData() + at, size));
                    if (found != ids.cend() && found.value() != static_cast<int>(i) &&
                        std::find(references.begin(), references.end(),
                                  found.value()) == references.end())
                        references.push_back(found.value());
                }
            }
        }
        return QString();
    }
    hash.addData(bytes);
    return QString::fromLatin1(hash.result().toHex());
}


QString CacheManager::evaluatedVisualStateHash(const Title &title, double time,
                                               const QString &known_content_hash) const
{
    /* The immutable content hash identifies the title/cue variant. This second,
     * deliberately small hash identifies only the values that can change at a
     * timeline sample. Equal hashes therefore mean equal renderer input and an
     * already rendered frame can be reused without invoking Cairo again. */
    QCryptographicHash hash(QCryptographicHash::Sha1);
    hash.addData((known_content_hash.isEmpty() ? contentHash(title) : known_content_hash).toUtf8());
    auto add = [&](const auto &value) {
        QByteArray bytes;
        QDataStream stream(&bytes, QIODevice::WriteOnly);
        stream.setVersion(QDataStream::Qt_5_15);
        stream.setByteOrder(QDataStream::LittleEndian);
        stream << value;
        hash.addData(bytes);
    };
    double sample_time = time;
    auto add_anim = [&](const AnimatedProperty &p) {
        if (p.is_animated()) add(p.evaluate(sample_time));
    };
    auto add_discrete = [&](const AnimatedDiscreteProperty &p) {
        if (p.is_animated()) add(QString::fromStdString(p.evaluate(sample_time)));
    };
    auto add_vec = [&](const AnimatedVec2Property &p) {
        if (!p.is_animated()) return;
        const Vec2Value v = p.evaluate(sample_time);
        add(v.x); add(v.y); add(v.z);
    };
    auto add_vec3 = [&](const AnimatedVec3Property &p) {
        if (!p.is_animated()) return;
        const Vec3Value v = p.evaluate(sample_time);
        add(v.x); add(v.y); add(v.z);
    };
    auto add_effect = [&](const LayerEffect &e) {
        add_anim(e.enabled_prop); add_anim(e.opacity_prop); add_anim(e.size_prop);
        add_anim(e.distance_prop); add_anim(e.angle_prop); add_anim(e.spread_prop);
        add_anim(e.falloff_prop); add_anim(e.amount_prop); add_anim(e.scale_prop);
        add_anim(e.softness_prop); add_anim(e.roundness_prop); add_anim(e.speed_prop);
        add_anim(e.center_x_prop); add_anim(e.center_y_prop); add_anim(e.complexity_prop);
        add_anim(e.evolution_prop); add_anim(e.stroke_width_prop); add_anim(e.stroke_opacity_prop);
        add_anim(e.trim_start_prop); add_anim(e.trim_end_prop); add_anim(e.trim_offset_prop);
        add_anim(e.padding_left_prop); add_anim(e.padding_right_prop); add_anim(e.padding_top_prop);
        add_anim(e.padding_bottom_prop); add_anim(e.corner_radius_tl_prop);
        add_anim(e.corner_radius_tr_prop); add_anim(e.corner_radius_br_prop);
        add_anim(e.corner_radius_bl_prop); add_anim(e.color_a); add_anim(e.color_r);
        add_anim(e.color_g); add_anim(e.color_b); add_anim(e.stroke_color_a);
        add_anim(e.stroke_color_r); add_anim(e.stroke_color_g); add_anim(e.stroke_color_b);
        add_anim(e.secondary_color_a); add_anim(e.secondary_color_r);
        add_anim(e.secondary_color_g); add_anim(e.secondary_color_b);
        if ((e.type == LayerEffectType::Noise || e.type == LayerEffectType::Grain || e.type == LayerEffectType::FilmDistortion || e.type == LayerEffectType::AnalogDistortion || e.type == LayerEffectType::DigitalDistortion || e.type == LayerEffectType::LensFlare) && e.effect_animated && e.enabled)
            add(sample_time);
    };

    sample_time = time;
    add_discrete(title.active_camera);
    add(title.lighting_enabled);
    add(title.default_light_enabled);
    add(title.environment_enabled);
    add(QString::fromStdString(title.environment_path));
    add(title.environment_rotation);
    add((quint32)title.environment_color);
    add(title.environment_intensity);
    add(title.environment_exposure);
    add(TitlePreferences::shadow_map_size_px());
    add(TitlePreferences::depth_supersample_factor());
    add(TitlePreferences::mesh_simplification_level());
    add(TitlePreferences::ambient_occlusion_enabled());
    add(TitlePreferences::ambient_occlusion_intensity_percent());
    add(TitlePreferences::ambient_occlusion_radius_px());
    add(TitlePreferences::planar_reflections_enabled());
    add(TitlePreferences::screen_space_reflections_enabled());
    if (!TitlePreferences::ray_tracing_enabled())
        add(QStringLiteral("no-ray-tracing"));
    if (TitlePreferences::ray_reconstruction_enabled())
        add(QStringLiteral("ray-reconstruction"));
    if (const int upscaler = TitlePreferences::ray_upscaler())
        add(QStringLiteral("ray-upscaler-%1-%2").arg(upscaler).arg(TitlePreferences::ray_upscale_quality()));
    for (const TitleLight &light : title.lights) {
        add(light.enabled); add((int)light.type); add((int)light.falloff);
        add_vec3(light.position); add_vec3(light.target);
        add_anim(light.color_a); add_anim(light.color_r);
        add_anim(light.color_g); add_anim(light.color_b);
        add_anim(light.intensity); add_anim(light.source_size);
        add_anim(light.falloff_distance); add_anim(light.cone_angle);
        add_anim(light.cone_feather); add(light.casts_shadows);
        add(quint64(light.ies ? light.ies->id : 0)); add_anim(light.ies_rotation);
        add_anim(light.shadow_darkness); add_anim(light.shadow_softness);
        add_anim(light.shadow_bias);
    }
    /* Light layers are sampled on the title clock, like the renderer. */
    for (const auto &light_layer : title.layers) {
        if (!light_layer || light_layer->type != LayerType::Light)
            continue;
        const TitleLight &light = light_layer->light;
        add_vec3(light.position);
        add_vec3(light.target);
        add_anim(light.color_a);
        add_anim(light.color_r);
        add_anim(light.color_g);
        add_anim(light.color_b);
        add_anim(light.intensity);
        add_anim(light.source_size);
        add_anim(light.falloff_distance);
        add_anim(light.cone_angle);
        add_anim(light.cone_feather);
        add_anim(light.ies_rotation);
        add_anim(light.shadow_darkness);
        add_anim(light.shadow_softness);
        add_anim(light.shadow_bias);
    }
    for (const TitleCamera &camera : title.cameras) {
        add_anim(camera.position_x); add_anim(camera.position_y); add_anim(camera.position_z);
        add(camera.position_3d_path_enabled);
        if (camera.position_3d_path_enabled)
            add_vec3(camera.position_3d);
        add_anim(camera.target_x); add_anim(camera.target_y); add_anim(camera.target_z);
        add(camera.target_3d_path_enabled);
        if (camera.target_3d_path_enabled)
            add_vec3(camera.target_3d);
        add_anim(camera.orientation_x); add_anim(camera.orientation_y); add_anim(camera.orientation_z);
        add_anim(camera.rotation_x); add_anim(camera.rotation_y); add_anim(camera.rotation_z);
        add_anim(camera.focal_length); add_anim(camera.field_of_view); add_anim(camera.zoom);
        add_anim(camera.near_clip); add_anim(camera.far_clip); add_anim(camera.projection_mode);
    }

    for (const auto &layer : title.layers) {
        if (!layer) continue;
        sample_time = cache_layer_sample_time(title, *layer, time);
        /* Visibility boundaries are renderer state even when no numeric
         * property is animated. Hash the resolved active flag, not raw time. */
        add(layer->visible && sample_time >= layer->in_time && sample_time <= layer->out_time);
        const double layer_time = sample_time;
        sample_time = std::max(0.0, layer_time - layer->in_time);
        add_vec(layer->position); add_anim(layer->position_z);
        if (layer->position_3d_path_enabled)
            add_vec3(layer->position_3d);
        add_vec(layer->scale); add_anim(layer->scale_z);
        add_anim(layer->rotation); add_anim(layer->rotation_x); add_anim(layer->rotation_y);
        add_anim(layer->anchor_z); add_anim(layer->orientation_x);
        add_anim(layer->orientation_y); add_anim(layer->orientation_z);
        add_discrete(layer->camera_assignment);
        add_anim(layer->geometry_extrusion_depth);
        add_anim(layer->geometry_bevel_depth);
        add(layer->geometry_bevel_segments);
        add(layer->geometry_bevel_front); add(layer->geometry_bevel_back);
        add(layer->geometry_bevel_curvature);
        add(layer->geometry_bevel_width_percent);
        add(layer->geometry_bevel_chisel); add(layer->material_shade_type);
        add(layer->geometry_bake_ambient_occlusion);
        add(QString::fromStdString(layer->baked_ambient_occlusion ? layer->baked_ambient_occlusion->signature : std::string()));
        add(layer->geometry_bevel_enabled);
        add(layer->geometry_bevel_custom);
        add(layer->geometry_bevel_sample_straight);
        add(layer->geometry_bevel_sample_even);
        for (const BevelCurvePoint &point : layer->geometry_bevel_curve) {
            add(point.x); add(point.y); add(point.smooth);
        }
        add(layer->geometry_extrusion_direction);
        add(layer->geometry_facet_angle);
        if (layer->type == LayerType::Object3D) {
            add((int)layer->object3d_primitive);
            add(layer->object3d_segments);
            add(layer->object3d_torus_thickness);
            add(layer->object3d_axis);
            add(layer->object3d_arc_angle);
            add(QString::fromStdString(layer->object3d_model_path));
            add(QString::fromStdString(layer->object3d_model_object));
            add(layer->material_emissive_scene);
        }
        add(layer->material_self_shadow);
        add(layer->material_alpha_shadows);
        add(layer->material_planar_reflector);
        add(layer->material_normal_strength);
        for (const std::string *map : {&layer->material_diffuse_map,
                 &layer->material_specular_map,
                 &layer->material_metallic_map, &layer->material_roughness_map,
                 &layer->material_normal_map,
                 &layer->material_emissive_map,
                 &layer->material_emissive_strength_map}) {
            add(QString::fromStdString(*map));
            if (!map->empty()) {
                const QFileInfo map_info(QString::fromStdString(*map));
                add(map_info.exists()); add(map_info.size());
                add(map_info.lastModified().toMSecsSinceEpoch());
            }
        }
        for (const ObjectMaterialEdit &edit : layer->object3d_material_edits) {
            add(QString::fromStdString(edit.key()));
            for (const auto *map : edit.maps()) {
                if (!*map || (*map)->empty())
                    continue;
                const QFileInfo map_info(QString::fromStdString(**map));
                add(map_info.exists()); add(map_info.size());
                add(map_info.lastModified().toMSecsSinceEpoch());
            }
        }
        add(layer->transform_quad_tl_x); add(layer->transform_quad_tl_y);
        add(layer->transform_quad_tr_x); add(layer->transform_quad_tr_y);
        add(layer->transform_quad_br_x); add(layer->transform_quad_br_y);
        add(layer->transform_quad_bl_x); add(layer->transform_quad_bl_y);
        add_anim(layer->opacity);
        add_anim(layer->material_specular);
        add_anim(layer->material_metallic); add_anim(layer->material_roughness);
        add_anim(layer->material_alpha); add_anim(layer->material_ior);
        add_anim(layer->material_emissive_color_a);
        add_anim(layer->material_emissive_color_r);
        add_anim(layer->material_emissive_color_g);
        add_anim(layer->material_emissive_color_b);
        add_anim(layer->material_emissive_intensity);
        add_vec(layer->size); add_vec(layer->image_size); add_vec(layer->origin_prop);
        add_anim(layer->font_size_prop); add_anim(layer->char_tracking_prop);
        add_anim(layer->char_scale_x_prop); add_anim(layer->char_scale_y_prop);
        add_anim(layer->baseline_shift_prop); add_anim(layer->text_color_a);
        add_anim(layer->text_color_r); add_anim(layer->text_color_g); add_anim(layer->text_color_b);
        add_anim(layer->paragraph_indent_left_prop); add_anim(layer->paragraph_indent_right_prop);
        add_anim(layer->paragraph_indent_first_line_prop); add_anim(layer->paragraph_space_before_prop);
        add_anim(layer->paragraph_space_after_prop); add_anim(layer->fill_color_a);
        add_anim(layer->fill_color_r); add_anim(layer->fill_color_g); add_anim(layer->fill_color_b);
        add_anim(layer->stroke_color_a); add_anim(layer->stroke_color_r);
        add_anim(layer->stroke_color_g); add_anim(layer->stroke_color_b);
        add_anim(layer->stroke_offset_prop);
        add_anim(layer->stroke_width_prop);
        add_anim(layer->background_enabled_prop); add_anim(layer->background_opacity_prop);
        add_anim(layer->background_padding_x_prop); add_anim(layer->background_padding_y_prop);
        add_anim(layer->background_padding_left_prop); add_anim(layer->background_padding_right_prop);
        add_anim(layer->background_padding_top_prop); add_anim(layer->background_padding_bottom_prop);
        add_anim(layer->background_corner_radius_prop); add_anim(layer->background_corner_radius_tl_prop);
        add_anim(layer->background_corner_radius_tr_prop); add_anim(layer->background_corner_radius_br_prop);
        add_anim(layer->background_corner_radius_bl_prop); add_anim(layer->background_stroke_width_prop);
        add_anim(layer->background_stroke_opacity_prop); add_anim(layer->background_color_a);
        add_anim(layer->background_color_r); add_anim(layer->background_color_g);
        add_anim(layer->background_color_b); add_anim(layer->background_stroke_color_a);
        add_anim(layer->background_stroke_color_r); add_anim(layer->background_stroke_color_g);
        add_anim(layer->background_stroke_color_b); add_anim(layer->shadow_enabled_prop);
        add_anim(layer->shadow_opacity_prop); add_anim(layer->shadow_distance_prop);
        add_anim(layer->shadow_angle_prop); add_anim(layer->shadow_blur_prop);
        add_anim(layer->shadow_spread_prop); add_anim(layer->shadow_color_a);
        add_anim(layer->shadow_color_r); add_anim(layer->shadow_color_g); add_anim(layer->shadow_color_b);
        for (const auto &effect : layer->effects) add_effect(effect);
        for (const auto &transition : layer->transitions) {
            if (!transition.enabled)
                continue;
            add(layer_transition_progress(transition, layer->in_time, layer->out_time, layer_time));
        }
    }
    return QString::fromLatin1(hash.result().toHex());
}


QString CacheManager::adaptiveVisualStateHash(const Title &title, double time,
                                              const QString &known_content_hash) const
{
    /* Conservative perceptual sampling. Values are quantized below a visible
     * pixel/opacity threshold so extremely slow animation can share a sample
     * while visibility boundaries and discrete states remain exact. */
    QCryptographicHash hash(QCryptographicHash::Sha1);
    hash.addData((known_content_hash.isEmpty() ? contentHash(title) : known_content_hash).toUtf8());
    auto add = [&](const auto &value) {
        QByteArray bytes;
        QDataStream stream(&bytes, QIODevice::WriteOnly);
        stream.setVersion(QDataStream::Qt_5_15);
        stream.setByteOrder(QDataStream::LittleEndian);
        stream << value;
        hash.addData(bytes);
    };
    auto quant = [](double value, double step) -> qint64 {
        if (!std::isfinite(value) || step <= 0.0)
            return 0;
        return qRound64(value / step);
    };
    double sample_time = time;
    auto add_anim = [&](const AnimatedProperty &p, double step) {
        if (p.is_animated()) add(quant(p.evaluate(sample_time), step));
    };
    auto add_vec = [&](const AnimatedVec2Property &p, double step) {
        if (!p.is_animated()) return;
        const Vec2Value v = p.evaluate(sample_time);
        add(quant(v.x, step)); add(quant(v.y, step)); add(quant(v.z, step));
    };
    auto add_vec3 = [&](const AnimatedVec3Property &p, double step) {
        if (!p.is_animated()) return;
        const Vec3Value v = p.evaluate(sample_time);
        add(quant(v.x, step)); add(quant(v.y, step)); add(quant(v.z, step));
    };
    auto add_discrete = [&](const AnimatedDiscreteProperty &p) {
        if (p.is_animated()) add(QString::fromStdString(p.evaluate(sample_time)));
    };
    auto add_effect = [&](const LayerEffect &e) {
        add_anim(e.enabled_prop, 1.0);
        add_anim(e.opacity_prop, 0.002);
        add_anim(e.size_prop, 0.25);
        add_anim(e.distance_prop, 0.25);
        add_anim(e.angle_prop, 0.05);
        add_anim(e.spread_prop, 0.25);
        add_anim(e.falloff_prop, 0.002);
        add_anim(e.amount_prop, 0.002); add_anim(e.scale_prop, 0.002);
        add_anim(e.softness_prop, 0.002); add_anim(e.roundness_prop, 0.002);
        add_anim(e.speed_prop, 0.002); add_anim(e.center_x_prop, 0.0005);
        add_anim(e.center_y_prop, 0.0005); add_anim(e.complexity_prop, 0.05);
        add_anim(e.evolution_prop, 0.01);
        add_anim(e.stroke_width_prop, 0.25);
        add_anim(e.stroke_opacity_prop, 0.002);
        add_anim(e.trim_start_prop, 0.002); add_anim(e.trim_end_prop, 0.002);
        add_anim(e.trim_offset_prop, 0.01);
        add_anim(e.padding_left_prop, 0.25); add_anim(e.padding_right_prop, 0.25);
        add_anim(e.padding_top_prop, 0.25); add_anim(e.padding_bottom_prop, 0.25);
        add_anim(e.corner_radius_tl_prop, 0.25); add_anim(e.corner_radius_tr_prop, 0.25);
        add_anim(e.corner_radius_br_prop, 0.25); add_anim(e.corner_radius_bl_prop, 0.25);
        add_anim(e.color_a, 1.0 / 255.0); add_anim(e.color_r, 1.0 / 255.0);
        add_anim(e.color_g, 1.0 / 255.0); add_anim(e.color_b, 1.0 / 255.0);
        add_anim(e.stroke_color_a, 1.0 / 255.0); add_anim(e.stroke_color_r, 1.0 / 255.0);
        add_anim(e.stroke_color_g, 1.0 / 255.0); add_anim(e.stroke_color_b, 1.0 / 255.0);
        add_anim(e.secondary_color_a, 1.0 / 255.0);
        add_anim(e.secondary_color_r, 1.0 / 255.0);
        add_anim(e.secondary_color_g, 1.0 / 255.0);
        add_anim(e.secondary_color_b, 1.0 / 255.0);
        if ((e.type == LayerEffectType::Noise || e.type == LayerEffectType::Grain || e.type == LayerEffectType::FilmDistortion || e.type == LayerEffectType::AnalogDistortion || e.type == LayerEffectType::DigitalDistortion || e.type == LayerEffectType::LensFlare) && e.effect_animated && e.enabled)
            add(quant(sample_time, 1.0 / 240.0));
    };
