/* The title's cameras as Blender shows them: from the eye to a frame with the
 * proportions and the angle of the picture, and a triangle on its upper edge,
 * filled on the camera the title is seen through. */
namespace {

struct CameraWire {
    std::vector<WireLine> lines;
    WireLine triangle;
};

static CameraWire camera_wire(const Title &title, const WireView &view,
                              const fxm::transform3d::CameraRenderState &lens,
                              const QVector3D &position, const QVector3D &forward,
                              const QVector3D &up)
{
    CameraWire wire;
    /* One size in the scene; larger when far away, to be found and clicked. */
    double half = std::max(title.width, title.height) * 0.045;
    half = std::max(half, view.pixel(position) * 13.0);
    const double aspect = std::max(0.01, static_cast<double>(lens.aspect));
    const float x = static_cast<float>(aspect >= 1.0 ? half : half * aspect);
    const float y = static_cast<float>(aspect >= 1.0 ? half / aspect : half);
    const bool perspective = lens.projection == CameraProjection::Perspective;
    const double depth = perspective
        ? std::clamp(y / std::tan(qDegreesToRadians(std::clamp(
              static_cast<double>(lens.vertical_fov), 1.0, 170.0)) * 0.5), half * 0.3, half * 6.0)
        : half * 2.0;
    const QVector3D right = QVector3D::crossProduct(forward, up).normalized();
    const QVector3D frame = position + forward * static_cast<float>(depth);
    const QVector3D sides[] = {-right * x + up * y, right * x + up * y,
                               right * x - up * y, -right * x - up * y};
    WireLine edge{{}, true};
    for (const QVector3D &corner : sides) {
        edge.points.push_back(frame + corner);
        wire.lines.push_back({{perspective ? position : position + corner, frame + corner}});
    }
    wire.lines.push_back(edge);
    if (!perspective)
        wire.lines.push_back({{position + sides[0], position + sides[1],
                               position + sides[2], position + sides[3]}, true});
    const float size = 0.7f * std::min(x, y);
    wire.triangle = {{frame + up * (y * 1.12f) - right * size, frame + up * (y * 1.12f) + right * size,
                      frame + up * (y * 1.12f + size)}, true};
    return wire;
}

} // namespace

TitleCamera *CanvasPreview::title_camera(const std::string &id) const
{
    if (title_ && !id.empty())
        for (TitleCamera &camera : title_->cameras)
            if (camera.id == id)
                return &camera;
    return nullptr;
}

bool CanvasPreview::title_camera_pose(const std::string &id, CameraPose &pose) const
{
    fxm::transform3d::CameraRenderState state;
    if (!title_camera(id) || !fxm::transform3d::camera_render_state(*title_, playhead_, state, id))
        return false;
    bool invertible = false;
    const QMatrix4x4 world = state.view.inverted(&invertible);
    if (!invertible)
        return false;
    pose.position = world.map(QVector3D());
    pose.forward = -world.mapVector(QVector3D(0.0f, 0.0f, 1.0f)).normalized();
    pose.up = world.mapVector(QVector3D(0.0f, 1.0f, 0.0f)).normalized();
    return true;
}

/* It keeps its distance to its target, which goes along. */
void CanvasPreview::set_title_camera_pose(TitleCamera &camera, const CameraPose &pose)
{
    CameraPose before;
    double distance = 1000.0;
    if (camera.use_canvas_default) {
        distance = std::max(1.0, camera.focal_length.evaluate(playhead_) * camera.zoom.evaluate(playhead_));
    } else if (title_camera_pose(camera.id, before)) {
        const Vec3Value target = evaluated_camera_target_3d(camera, playhead_);
        distance = std::max(1.0f, (QVector3D(target.x, target.y, target.z) - before.position).length());
    }
    give_camera_a_place(*title_, camera, playhead_);
    const QVector3D forward = pose.forward.normalized();
    const QVector3D right = view_right(forward);
    double roll = qRadiansToDegrees(std::atan2(
        static_cast<double>(QVector3D::dotProduct(pose.up, right)),
        static_cast<double>(QVector3D::dotProduct(pose.up, QVector3D::crossProduct(right, forward)))));
    if (std::abs(roll) < 0.01)
        roll = 0.0;
    write_camera_pose(camera, playhead_, pose.position, forward, roll, distance);
}

std::string CanvasPreview::camera_at_view_pos(const QPointF &view_point) const
{
    if (!title_ || editor_3d_view_ == Editor3DView::ActiveCamera || !overlay_graphics_visible_)
        return {};
    const auto projection = projection_title();
    const WireView view(*projection, playhead_, {}, view_scale(),
                        [this](const QPointF &point) { return canvas_to_view(point); });
    if (!view.valid())
        return {};
    std::string nearest;
    double nearest_depth = std::numeric_limits<double>::max();
    for (const TitleCamera &camera : title_->cameras) {
        CameraPose pose;
        fxm::transform3d::CameraRenderState lens;
        if (!camera.asset_space_owner_id.empty() || !title_camera_pose(camera.id, pose) ||
            !fxm::transform3d::camera_render_state(*title_, playhead_, lens, camera.id))
            continue;
        const double depth = view.depth(pose.position);
        CameraWire wire = camera_wire(*title_, view, lens, pose.position, pose.forward, pose.up);
        wire.lines.push_back(wire.triangle);
        if (depth < nearest_depth && view.hit(wire.lines, view_point, 5.0)) {
            nearest = camera.id;
            nearest_depth = depth;
        }
    }
    return nearest;
}

/* A click on a camera chooses it instead of the layers; one elsewhere lets
 * it go, and goes on. */
bool CanvasPreview::choose_scene_camera(QMouseEvent *ev)
{
    if (!ev || ev->button() != Qt::LeftButton || active_tool_ != CanvasTool::Selection)
        return false;
    const std::string camera = camera_at_view_pos(ev->position());
    if (camera.empty() && selected_camera_id_.empty())
        return false;
    selected_camera_id_ = camera;
    if (!camera.empty()) {
        selected_layer_ids_.clear();
        sel_layer_id_.clear();
        emit layers_selected({});
        selected_camera_id_ = camera;
        emit gizmo_space_changed(static_cast<int>(gizmo_space()));
        setFocus(Qt::MouseFocusReason);
        ev->accept();
    }
    invalidate_canvas_overlay_caches();
    update();
    return !camera.empty();
}

void CanvasPreview::draw_scene_cameras(QPainter &p)
{
    if (!title_ || editor_3d_view_ == Editor3DView::ActiveCamera)
        return;
    const auto projection = projection_title();
    const WireView view(*projection, playhead_, {}, view_scale(),
                        [this](const QPointF &point) { return canvas_to_view(point); });
    if (!view.valid())
        return;
    const std::string active = fxm::transform3d::resolved_active_camera_id(*title_, playhead_);
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    for (const TitleCamera &camera : title_->cameras) {
        CameraPose pose;
        fxm::transform3d::CameraRenderState lens;
        if (!camera.asset_space_owner_id.empty() || !title_camera_pose(camera.id, pose) ||
            !fxm::transform3d::camera_render_state(*title_, playhead_, lens, camera.id))
            continue;
        const bool selected = camera.id == selected_camera_id_;
        const QColor color = selected ? kWireActiveColor
            : camera.id == hovered_camera_id_ ? kWireHoverColor : kWireColor;
        CameraWire wire = camera_wire(*title_, view, lens, pose.position, pose.forward, pose.up);
        if (selected && !camera.use_canvas_default) {
            /* What it looks at, and its middle. */
            const Vec3Value aimed = evaluated_camera_target_3d(camera, playhead_);
            const QVector3D target(aimed.x, aimed.y, aimed.z);
            const float arm = static_cast<float>(view.pixel(target) * 6.0);
            wire.lines.push_back({{pose.position, target}, false, true, 1.0});
            for (const QVector3D &axis : {QVector3D(arm, 0.0f, 0.0f), QVector3D(0.0f, arm, 0.0f),
                                          QVector3D(0.0f, 0.0f, arm)})
                wire.lines.push_back({{target - axis, target + axis}});
        }
        wire.lines.push_back(wire.triangle);
        view.draw(p, wire.lines, color);
        if (camera.id == active) {
            QPolygonF filled;
            for (const QVector3D &corner : wire.triangle.points) {
                QPointF point;
                if (view.point(corner, point))
                    filled << point;
            }
            if (filled.size() == 3) {
                p.setPen(Qt::NoPen);
                p.setBrush(color);
                p.drawPolygon(filled);
            }
        }
        QPointF mark;
        if ((selected || camera.id == hovered_camera_id_) && view.point(pose.position, mark)) {
            p.setPen(color);
            p.drawText(QRectF(mark.x() - 130.0, mark.y() + 14.0, 260.0, 24.0),
                       Qt::AlignHCenter | Qt::AlignVCenter, QString::fromStdString(camera.name));
        }
    }
    p.restore();
}
