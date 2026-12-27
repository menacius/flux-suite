/* Moving through a 3D title: the editor's own view, or the camera the title is
 * seen through. Both are the same pose here (a pivot, the distance to it, the
 * direction and the roll); "Active Camera" writes it into the camera, at the
 * playhead where the camera is animated. */
namespace {

/* Lengths in title units a second; 200 are a metre in the virtual sets. */
constexpr double kFlySpeed = 400.0, kFlySlowest = 4.0, kFlyFastest = 40000.0;
constexpr double kFlyDegreesPerPixel = 0.11;

static bool rotation_is_animated(const TitleCamera &camera)
{
    return camera.rotation_x.is_animated() || camera.rotation_y.is_animated() ||
           camera.rotation_z.is_animated() || camera.orientation_x.is_animated() ||
           camera.orientation_y.is_animated() || camera.orientation_z.is_animated();
}

static QQuaternion camera_rotation(const TitleCamera &camera, double time)
{
    const auto angles = [time](const AnimatedProperty &x, const AnimatedProperty &y,
                               const AnimatedProperty &z) {
        return QQuaternion::fromEulerAngles(static_cast<float>(x.evaluate(time)),
                                            static_cast<float>(y.evaluate(time)),
                                            static_cast<float>(z.evaluate(time)));
    };
    return angles(camera.orientation_x, camera.orientation_y, camera.orientation_z) *
           angles(camera.rotation_x, camera.rotation_y, camera.rotation_z);
}

/* The canvas's own camera keeps the picture it had, as one with a place. */
static void give_camera_a_place(const Title &title, TitleCamera &camera, double time)
{
    if (!camera.use_canvas_default)
        return;
    fxm::transform3d::CameraRenderState state;
    fxm::transform3d::camera_render_state(title, time, state, camera.id);
    camera.use_canvas_default = false;
    if (state.projection == CameraProjection::Perspective)
        set_animated_value(camera.field_of_view, time, state.vertical_fov);
}

/* roll: degrees around `forward`, from level. distance: to its target. */
static void write_camera_pose(TitleCamera &camera, double time, const QVector3D &position,
                              const QVector3D &forward, double roll, double distance)
{
    QVector3D aim = forward;
    if (rotation_is_animated(camera)) {
        /* Its rotation has keyframes and stays: the target makes up for it. */
        aim = camera_rotation(camera, time).inverted().rotatedVector(forward);
    } else {
        const QVector3D angles = roll == 0.0 ? QVector3D()
            : QQuaternion::fromAxisAndAngle(forward, static_cast<float>(roll)).toEulerAngles();
        camera.rotation_x.static_value = angles.x();
        camera.rotation_y.static_value = angles.y();
        camera.rotation_z.static_value = angles.z();
        camera.orientation_x.static_value = camera.orientation_y.static_value =
            camera.orientation_z.static_value = 0.0;
    }
    const QVector3D target = position + aim * static_cast<float>(distance);
    promote_camera_spatial_tracks(camera);
    set_animated_value(camera.position_3d, time,
                       Vec3Value{position.x(), position.y(), position.z()});
    set_animated_value(camera.target_3d, time,
                       Vec3Value{target.x(), target.y(), target.z()});
    mirror_camera_vector_track_to_legacy(camera.position_3d, time,
                                         camera.position_x, camera.position_y, camera.position_z);
    mirror_camera_vector_track_to_legacy(camera.target_3d, time,
                                         camera.target_x, camera.target_y, camera.target_z);
}

/* The key by its place on a Latin keyboard: a Greek one types other letters. */
static int navigation_key(const QKeyEvent &event)
{
#ifdef _WIN32
    const quint32 key = event.nativeVirtualKey();
    if (key >= 'A' && key <= 'Z')
        return static_cast<int>(key);
    if (key == VK_OEM_3)
        return Qt::Key_QuoteLeft;
#endif
    return event.key();
}

} // namespace

bool CanvasPreview::title_has_3d_layers() const
{
    return title_ && std::any_of(title_->layers.begin(), title_->layers.end(),
        [](const std::shared_ptr<Layer> &layer) {
            return layer && layer->dimension_mode == LayerDimensionMode::ThreeD;
        });
}

TitleCamera *CanvasPreview::viewed_title_camera() const
{
    if (!title_ || title_->cameras.empty())
        return nullptr;
    const std::string id = fxm::transform3d::resolved_active_camera_id(*title_, playhead_);
    for (TitleCamera &camera : title_->cameras)
        if (camera.id == id)
            return &camera;
    return &title_->cameras.front();
}

bool CanvasPreview::navigation_moves_camera() const
{
    return editor_3d_view_ == Editor3DView::ActiveCamera &&
           editor_3d_camera_follows_ && title_has_3d_layers() && viewed_title_camera();
}

/* The editor's pose is that of the title's camera from here on. */
void CanvasPreview::take_pose_from_camera()
{
    const TitleCamera *camera = viewed_title_camera();
    fxm::transform3d::CameraRenderState state;
    if (!camera || !fxm::transform3d::camera_render_state(*title_, playhead_, state, camera->id))
        return;
    bool invertible = false;
    const QMatrix4x4 world = state.view.inverted(&invertible);
    if (!invertible)
        return;
    const QVector3D position = world.map(QVector3D());
    const QVector3D forward = -world.mapVector(QVector3D(0.0f, 0.0f, 1.0f)).normalized();
    const QVector3D up = world.mapVector(QVector3D(0.0f, 1.0f, 0.0f)).normalized();
    const QVector3D right = view_right(forward);
    double distance = std::max(1.0, camera->focal_length.evaluate(playhead_) *
                                        camera->zoom.evaluate(playhead_));
    if (!camera->use_canvas_default) {
        const Vec3Value target = evaluated_camera_target_3d(*camera, playhead_);
        distance = (QVector3D(target.x, target.y, target.z) - position).length();
    }
    editor_3d_distance_ = std::clamp(distance, 1.0, 10000000.0);
    const Vec3Value aimed = evaluated_camera_target_3d(*camera, playhead_);
    const QVector3D target(aimed.x, aimed.y, aimed.z);
    editor_3d_target_ = position + forward * static_cast<float>(editor_3d_distance_);
    if (!camera->use_canvas_default && (editor_3d_target_ - target).length() < 0.5f)
        editor_3d_target_ = target; /* not a little off after every move */
    editor_3d_pitch_ = std::clamp(qRadiansToDegrees(std::asin(
        std::clamp(static_cast<double>(forward.y()), -1.0, 1.0))), -89.5, 89.5);
    editor_3d_yaw_ = qRadiansToDegrees(std::atan2(-static_cast<double>(forward.x()),
                                                  static_cast<double>(forward.z())));
    editor_3d_roll_ = qRadiansToDegrees(std::atan2(
        static_cast<double>(QVector3D::dotProduct(up, right)),
        static_cast<double>(QVector3D::dotProduct(up, QVector3D::crossProduct(right, forward)))));
    if (std::abs(editor_3d_roll_) < 0.01)
        editor_3d_roll_ = 0.0;
    editor_3d_perspective_ = state.projection == CameraProjection::Perspective;
    if (editor_3d_perspective_)
        editor_3d_fov_ = std::clamp(static_cast<double>(state.vertical_fov), 1.0, 170.0);
    else
        editor_3d_ortho_zoom_ = std::clamp(camera->zoom.evaluate(playhead_), 0.001, 1000.0);
}

/* The title's camera goes to the editor's pose. */
void CanvasPreview::give_pose_to_camera(bool with_lens)
{
    TitleCamera *camera = viewed_title_camera();
    if (!camera)
        return;
    give_camera_a_place(*title_, *camera, playhead_);
    if (with_lens)
        set_animated_value(camera->field_of_view, playhead_, editor_3d_fov_);

    const QVector3D forward = view_forward(editor_3d_yaw_, editor_3d_pitch_);
    const QVector3D position = editor_3d_target_ -
        forward * static_cast<float>(editor_3d_distance_);
    write_camera_pose(*camera, playhead_, position, forward, editor_3d_roll_, editor_3d_distance_);
    if (!editor_3d_perspective_ && editor_3d_view_ == Editor3DView::ActiveCamera)
        set_animated_value(camera->zoom, playhead_, editor_3d_ortho_zoom_);
}

/* Before the pose changes: which one it is, and what undoes it. */
bool CanvasPreview::prepare_navigation(bool needs_perspective)
{
    if (!title_ || read_only_)
        return false;
    navigation_camera_.reset();
    if (editor_3d_view_ == Editor3DView::ActiveCamera) {
        if (navigation_moves_camera()) {
            take_pose_from_camera();
            navigation_camera_ = std::make_unique<TitleCamera>(*viewed_title_camera());
            CacheManager::instance().setInteractiveBypass(true);
        } else {
            take_pose_from_camera();
            show_custom_view();
        }
    } else if (needs_perspective && editor_3d_view_ != Editor3DView::CustomPerspective) {
        set_editor_3d_view(Editor3DView::CustomPerspective);
    }
    navigation_start_ = {editor_3d_target_, editor_3d_distance_, editor_3d_yaw_,
                         editor_3d_pitch_, editor_3d_roll_, editor_3d_ortho_zoom_};
    navigation_changed_ = false;
    return true;
}

void CanvasPreview::show_custom_view()
{
    editor_3d_custom_view_used_ = true;
    editor_3d_perspective_ = true;
    editor_3d_view_ = Editor3DView::CustomPerspective;
    invalidate_editor_projection(true);
    emit editor_3d_view_changed(static_cast<int>(editor_3d_view_));
}

void CanvasPreview::navigation_moved()
{
    navigation_changed_ = true;
    if (navigation_camera_) {
        give_pose_to_camera(false);
        emit camera_navigated(false);
    }
    invalidate_editor_projection(true);
}

void CanvasPreview::finish_navigation(bool keep)
{
    if (!keep && navigation_changed_) {
        editor_3d_target_ = navigation_start_.target;
        editor_3d_distance_ = navigation_start_.distance;
        editor_3d_yaw_ = navigation_start_.yaw;
        editor_3d_pitch_ = navigation_start_.pitch;
        editor_3d_roll_ = navigation_start_.roll;
        editor_3d_ortho_zoom_ = navigation_start_.ortho_zoom;
        if (navigation_camera_ && title_)
            for (TitleCamera &camera : title_->cameras)
                if (camera.id == navigation_camera_->id)
                    camera = *navigation_camera_;
        invalidate_editor_projection(true);
    }
    const bool camera_moved = navigation_camera_ && navigation_changed_;
    navigation_camera_.reset();
    navigation_changed_ = false;
    if (camera_moved)
        emit camera_navigated(true);
}

/* Title units under a pixel of the widget, at the pivot. */
double CanvasPreview::navigation_units_per_pixel() const
{
    const double scale = std::max(0.0001, view_scale());
    if (!editor_3d_perspective_ || (editor_3d_view_ != Editor3DView::CustomPerspective &&
                                    editor_3d_view_ != Editor3DView::ActiveCamera))
        return 1.0 / (std::max(0.001, editor_3d_ortho_zoom_) * scale);
    return 2.0 * editor_3d_distance_ * std::tan(qDegreesToRadians(editor_3d_fov_ * 0.5)) /
           (std::max(1, title_ ? title_->height : 1080) * scale);
}

void CanvasPreview::set_navigation_tool(bool on)
{
    if (editor_3d_navigation_tool_ == on)
        return;
    editor_3d_navigation_tool_ = on;
    if (on) setCursor(Qt::OpenHandCursor); else unsetCursor();
    invalidate_canvas_overlay_caches();
    update();
    emit navigation_tool_changed(on);
}

void CanvasPreview::set_camera_follows_view(bool on)
{
    editor_3d_camera_follows_ = on;
    invalidate_canvas_overlay_caches();
    update();
}

void CanvasPreview::set_camera_to_view()
{
    TitleCamera *camera = viewed_title_camera();
    if (!camera || read_only_ || editor_3d_view_ != Editor3DView::CustomPerspective)
        return;
    give_pose_to_camera(true);
    if (camera->projection_mode.is_animated())
        set_animated_value(camera->projection_mode, playhead_, 0.0);
    else {
        camera->projection_mode.static_value = 0.0;
        camera->projection = CameraProjection::Perspective;
    }
    set_editor_3d_view(Editor3DView::ActiveCamera);
    emit camera_navigated(true);
}

/* Fly and walk: the mouse looks around, the keys move, as in Blender. */
void CanvasPreview::start_flying(bool walk)
{
    if (fly_.active || editor_3d_navigation_mode_ != Editor3DNavigationMode::None)
        return;
    settle_wheel_navigation();
    if (!prepare_navigation(true))
        return;
    if (!editor_3d_perspective_) {
        /* An orthographic camera has nowhere to fly to: the view does. */
        navigation_camera_.reset();
        show_custom_view();
    }
    fly_.active = true;
    fly_.walk = walk;
    fly_.velocity = QVector3D();
    fly_.keys.clear();
    fly_.cursor = QCursor::pos();
    fly_.clock.start();
    if (!fly_.timer) {
        fly_.timer = new QTimer(this);
        fly_.timer->setTimerType(Qt::PreciseTimer);
        fly_.timer->setInterval(12);
        connect(fly_.timer, &QTimer::timeout, this, &CanvasPreview::fly_on);
    }
    setFocus(Qt::OtherFocusReason);
    grabKeyboard();
    grabMouse(Qt::BlankCursor);
    QCursor::setPos(mapToGlobal(rect().center()));
    fly_.seen = QCursor::pos();
    fly_.timer->start();
    invalidate_canvas_overlay_caches();
    update();
    emit flying_changed(true);
}

void CanvasPreview::stop_flying(bool keep)
{
    if (!fly_.active)
        return;
    fly_.active = false;
    fly_.timer->stop();
    fly_.keys.clear();
    releaseMouse();
    releaseKeyboard();
    QCursor::setPos(fly_.cursor);
    if (editor_3d_navigation_tool_) setCursor(Qt::OpenHandCursor); else unsetCursor();
    finish_navigation(keep);
    invalidate_canvas_overlay_caches();
    update();
    emit flying_changed(false);
}

void CanvasPreview::fly_on()
{
    if (!fly_.active)
        return;
    const double seconds = std::min(0.1, double(fly_.clock.nsecsElapsed()) / 1.0e9);
    fly_.clock.restart();
    const auto held = [this](int key) { return fly_.keys.count(key) != 0; };
    const auto axis = [&](int more, int more2, int less, int less2) {
        return float(held(more) || held(more2)) - float(held(less) || held(less2));
    };
    const QVector3D forward = view_forward(editor_3d_yaw_, editor_3d_pitch_);
    /* Walking keeps to the floor's plane wherever the eyes look. */
    const QVector3D ahead = fly_.walk ? view_forward(editor_3d_yaw_, 0.0) : forward;
    QVector3D wanted = ahead * axis('W', Qt::Key_Up, 'S', Qt::Key_Down) +
        view_right(forward) * axis('D', Qt::Key_Right, 'A', Qt::Key_Left) +
        QVector3D(0.0f, -1.0f, 0.0f) * axis('E', Qt::Key_PageUp, 'Q', Qt::Key_PageDown);
    if (wanted.lengthSquared() > 1.0f)
        wanted.normalize();
    wanted *= static_cast<float>(fly_.speed * (held(Qt::Key_Shift) ? 4.0 : 1.0) *
                                 (held(Qt::Key_Control) || held(Qt::Key_Alt) ? 0.25 : 1.0));
    /* Starts and stops softly, within about a fifth of a second. */
    fly_.velocity += (wanted - fly_.velocity) *
        static_cast<float>(1.0 - std::exp(-seconds * 14.0));
    if (wanted.isNull() && fly_.velocity.length() < fly_.speed * 0.004)
        fly_.velocity = QVector3D();
    if (fly_.velocity.isNull())
        return;
    editor_3d_target_ += fly_.velocity * static_cast<float>(seconds);
    navigation_moved();
}

/* Turns where it stands: the pivot swings around the eye. */
void CanvasPreview::look_around(double yaw, double pitch)
{
    const QVector3D position = editor_3d_target_ -
        view_forward(editor_3d_yaw_, editor_3d_pitch_) * static_cast<float>(editor_3d_distance_);
    editor_3d_yaw_ = std::remainder(yaw, 360.0);
    editor_3d_pitch_ = std::clamp(pitch, -89.5, 89.5);
    editor_3d_target_ = position +
        view_forward(editor_3d_yaw_, editor_3d_pitch_) * static_cast<float>(editor_3d_distance_);
}

bool CanvasPreview::fly_event(QEvent *ev)
{
    if (!fly_.active || !ev)
        return false;
    switch (ev->type()) {
    case QEvent::MouseMove: {
        const QPoint at = QCursor::pos(), center = mapToGlobal(rect().center());
        const QPoint delta = at - fly_.seen, away = at - center;
        fly_.seen = at;
        /* Back to the middle only from far: each time costs a part of a pixel. */
        if (std::abs(away.x()) > width() / 4 || std::abs(away.y()) > height() / 4) {
            QCursor::setPos(center);
            fly_.seen = QCursor::pos();
        }
        if (!delta.isNull()) {
            look_around(editor_3d_yaw_ - delta.x() * kFlyDegreesPerPixel,
                        editor_3d_pitch_ + delta.y() * kFlyDegreesPerPixel);
            navigation_moved();
        }
        break;
    }
    case QEvent::MouseButtonPress:
        stop_flying(static_cast<QMouseEvent *>(ev)->button() != Qt::RightButton);
        navigation_ate_button_ = true;
        break;
    case QEvent::Wheel: {
        const double notches = static_cast<QWheelEvent *>(ev)->angleDelta().y() / 120.0;
        fly_.speed = std::clamp(fly_.speed * std::pow(1.2, notches), kFlySlowest, kFlyFastest);
        invalidate_canvas_overlay_caches();
        update();
        break;
    }
    case QEvent::KeyPress: {
        auto *key = static_cast<QKeyEvent *>(ev);
        const int code = navigation_key(*key);
        if (code == Qt::Key_Escape)
            stop_flying(false);
        else if (code == Qt::Key_Return || code == Qt::Key_Enter || code == Qt::Key_Space)
            stop_flying(true);
        else if (code == Qt::Key_Tab && !key->isAutoRepeat()) {
            fly_.walk = !fly_.walk;
            invalidate_canvas_overlay_caches();
            update();
        } else if (!key->isAutoRepeat())
            fly_.keys.insert(code);
        break;
    }
    case QEvent::KeyRelease:
        if (!static_cast<QKeyEvent *>(ev)->isAutoRepeat())
            fly_.keys.erase(navigation_key(*static_cast<QKeyEvent *>(ev)));
        break;
    case QEvent::ShortcutOverride:
    case QEvent::MouseButtonRelease:
    case QEvent::MouseButtonDblClick:
    case QEvent::ContextMenu:
        break;
    case QEvent::WindowDeactivate:
    case QEvent::FocusOut:
    case QEvent::Hide:
        stop_flying(true);
        return false;
    default:
        return false;
    }
    ev->accept();
    return true;
}

/* A turn of the wheel is one step of the undo history. */
void CanvasPreview::settle_wheel_navigation()
{
    if (!wheel_navigation_timer_ || !wheel_navigation_timer_->isActive())
        return;
    wheel_navigation_timer_->stop();
    finish_navigation(true);
}

/* The title goes: nothing of it is written or reported any more. */
void CanvasPreview::drop_navigation()
{
    navigation_camera_.reset();
    if (wheel_navigation_timer_)
        wheel_navigation_timer_->stop();
    stop_flying(true);
    end_editor_3d_navigation(true);
}

void CanvasPreview::draw_navigation_hint(QPainter &p)
{
    if (!title_ || (!fly_.active && !editor_3d_navigation_tool_))
        return;
    const QRectF area = canvas_view_rect().intersected(QRectF(rect()));
    if (!area.isValid())
        return;
    QString text = fly_.active
        ? fxm_tr(fly_.walk ? "OBSTitles.WalkHint" : "OBSTitles.FlyHint")
              .arg(fly_.speed / 200.0, 0, 'g', 2)
        : fxm_tr("OBSTitles.NavigateHint");
    const TitleCamera *camera = viewed_title_camera();
    if (camera && (navigation_camera_ || navigation_moves_camera()))
        text.prepend(QString::fromStdString(camera->name) + QStringLiteral("  \u00b7  "));
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    const QFontMetrics metrics(p.font());
    const double width = std::min(metrics.horizontalAdvance(text) + 22.0, area.width() - 16.0);
    const QRectF box(area.center().x() - width * 0.5, area.bottom() - metrics.height() - 24.0,
                     width, metrics.height() + 12.0);
    p.setPen(QPen(QColor(10, 10, 10, 190), 1.0));
    p.setBrush(QColor(35, 35, 35, 215));
    p.drawRoundedRect(box, 4.0, 4.0);
    p.setPen(QColor(245, 245, 245));
    p.drawText(box, Qt::AlignCenter, metrics.elidedText(text, Qt::ElideRight, int(width) - 12));
    p.restore();
}
