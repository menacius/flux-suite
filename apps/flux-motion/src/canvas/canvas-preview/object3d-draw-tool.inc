/* SketchUp-style drawing of 3D Object layers.
 *
 * 1. Press and drag: the base, on a plane picked from the view. Looking at
 *    the canvas (Active Camera, Front, Back) it is the canvas plane; looking
 *    down or up (Top, Bottom, a steep orbit) it is the ground plane; looking
 *    from the side it is the side plane. Shift keeps the base square.
 * 2. Release, then move: the base is pulled out of its plane towards the
 *    camera. Click to finish. Shift makes the height equal to the base;
 *    Esc or the right mouse button cancels.
 * A click without dragging places an object of the default size. Planes and
 * Custom models skip step 2: a plane has no height and a model keeps its own
 * proportions. So does a curved screen that is not drawn from above. Alt with the mouse still orbits, pans and dollies the view. */

namespace {

constexpr double kObject3DMinimumSide = 1.0;
constexpr double kObject3DDragThreshold = 4.0; /* view pixels */

bool object3d_primitive_is_round(Object3DPrimitive primitive)
{
    return primitive == Object3DPrimitive::Sphere ||
           primitive == Object3DPrimitive::Cylinder ||
           primitive == Object3DPrimitive::Cone ||
           primitive == Object3DPrimitive::Torus;
}

QVector3D object3d_axis_vector(int axis)
{
    return axis == 0 ? QVector3D(1.0f, 0.0f, 0.0f)
         : axis == 1 ? QVector3D(0.0f, 1.0f, 0.0f)
                     : QVector3D(0.0f, 0.0f, 1.0f);
}

float object3d_component(const QVector3D &v, int axis)
{
    return axis == 0 ? v.x() : axis == 1 ? v.y() : v.z();
}

void object3d_set_component(QVector3D &v, int axis, float value)
{
    if (axis == 0) v.setX(value);
    else if (axis == 1) v.setY(value);
    else v.setZ(value);
}

} // namespace

std::string CanvasPreview::object3d_camera_id() const
{
    /* The editor view camera, when one is shown, overrides this inside the
     * projection helpers. */
    return {};
}

void CanvasPreview::set_object3d_tool_active(Object3DPrimitive primitive,
                                             const QVector3D &model_size)
{
    if (pen_path_active_) finish_pen_path(false);
    commit_text_edit(true);
    set_navigation_tool(false);
    active_tool_ = CanvasTool::Object3D;
    object3d_tool_primitive_ = primitive;
    object3d_tool_model_size_ = model_size;
    object3d_draw_ = Object3DDrawState{};
    drawing_shape_ = false;
    color_picker_tooltip_visible_ = false;
    clear_path_point_selection();
    clear_corner_selection();
    invalidate_canvas_overlay_caches();
    setCursor(Qt::CrossCursor);
    setMouseTracking(true);
    update();
}

bool CanvasPreview::object3d_drawing_active() const
{
    return active_tool_ == CanvasTool::Object3D &&
           object3d_draw_.phase != Object3DDrawState::Phase::Idle;
}

void CanvasPreview::cancel_object3d_drawing()
{
    if (object3d_draw_.phase == Object3DDrawState::Phase::Idle)
        return;
    object3d_draw_ = Object3DDrawState{};
    gpu_overlay_dirty_ = true;
    invalidate_canvas_overlay_caches();
    update();
}

bool CanvasPreview::object3d_view_point(const QVector3D &world, QPointF &view) const
{
    const auto projection = projection_title();
    if (!projection)
        return false;
    QPointF canvas;
    if (!fxm::transform3d::project_world_point(
            *projection, world, playhead_, canvas, nullptr, object3d_camera_id()))
        return false;
    view = canvas_to_view(canvas);
    return std::isfinite(view.x()) && std::isfinite(view.y());
}

bool CanvasPreview::object3d_pick_plane(const QPointF &view_point,
                                        QVector3D &world) const
{
    const auto projection = projection_title();
    if (!projection)
        return false;
    return fxm::transform3d::canvas_point_on_world_plane(
        *projection, view_to_canvas(view_point), playhead_,
        object3d_draw_.plane_point, object3d_draw_.normal, world,
        object3d_camera_id());
}

bool CanvasPreview::begin_object3d_draw(QMouseEvent *ev)
{
    if (!ev || !title_ || active_tool_ != CanvasTool::Object3D)
        return false;
    if (ev->button() == Qt::RightButton &&
        object3d_draw_.phase != Object3DDrawState::Phase::Idle) {
        cancel_object3d_drawing();
        ev->accept();
        return true;
    }
    if (ev->button() != Qt::LeftButton)
        return false;
    if (object3d_draw_.phase == Object3DDrawState::Phase::Height) {
        /* The click that ends the pull. */
        update_object3d_height(ev->position(), ev->modifiers());
        commit_object3d_draw(true);
        ev->accept();
        return true;
    }
    const auto projection = projection_title();
    if (!projection)
        return false;

    /* The plane faces the view: its normal is the world axis closest to the
     * viewing direction through the middle of the canvas. */
    QVector3D origin, direction;
    if (!fxm::transform3d::canvas_world_ray(
            *projection, QPointF(title_->width * 0.5, title_->height * 0.5),
            playhead_, origin, direction, object3d_camera_id()))
        return false;
    const float ax = std::abs(direction.x());
    const float ay = std::abs(direction.y());
    const float az = std::abs(direction.z());
    Object3DDrawState state;
    state.axis = (az >= ax && az >= ay) ? 2 : (ay >= ax ? 1 : 0);
    const QVector3D axis = object3d_axis_vector(state.axis);
    /* Towards the camera, so a pull grows the object into view. */
    state.normal = QVector3D::dotProduct(axis, direction) > 0.0f ? -axis : axis;
    /* The canvas plane for a front view; otherwise the plane through the
     * point the editor view looks at (the middle of the canvas). */
    state.plane_point = state.axis == 2
        ? QVector3D(0.0f, 0.0f, 0.0f)
        : (editor_3d_view_ == Editor3DView::ActiveCamera
               ? QVector3D(static_cast<float>(title_->width * 0.5),
                           static_cast<float>(title_->height * 0.5), 0.0f)
               : editor_3d_target_);
    object3d_draw_ = state;
    QVector3D hit;
    if (!object3d_pick_plane(ev->position(), hit)) {
        object3d_draw_ = Object3DDrawState{};
        return false;
    }
    object3d_draw_.phase = Object3DDrawState::Phase::Base;
    object3d_draw_.base_start = hit;
    object3d_draw_.base_end = hit;
    object3d_draw_.press_view = ev->position();
    object3d_draw_.square = ev->modifiers().testFlag(Qt::ShiftModifier);
    gpu_overlay_dirty_ = true;
    update();
    ev->accept();
    return true;
}

void CanvasPreview::update_object3d_height(const QPointF &view_point,
                                           Qt::KeyboardModifiers modifiers)
{
    Object3DDrawState &d = object3d_draw_;
    const QVector3D base_center = (d.base_start + d.base_end) * 0.5f;
    QVector3D extent = d.base_end - d.base_start;
    const double side_a = std::abs(object3d_component(extent, (d.axis + 1) % 3));
    const double side_b = std::abs(object3d_component(extent, (d.axis + 2) % 3));
    if (modifiers.testFlag(Qt::ShiftModifier)) {
        d.height = std::max(kObject3DMinimumSide, std::max(side_a, side_b));
        return;
    }
    /* Follow the mouse along the screen image of the normal. When the normal
     * points mostly at the viewer its image is short and slanted towards the
     * vanishing point, and moving the mouse up pulls instead. */
    constexpr float kProbe = 100.0f;
    QPointF origin_view, normal_view, tangent_view;
    const bool have_origin = object3d_view_point(base_center, origin_view);
    const bool have_normal = have_origin &&
        object3d_view_point(base_center + d.normal * kProbe, normal_view);
    const QPointF axis_screen = have_normal ? normal_view - origin_view : QPointF();
    const double axis_length2 = QPointF::dotProduct(axis_screen, axis_screen);
    /* Pixels per world unit across the base, the scale of the vertical pull. */
    double tangent_pixels = 0.0;
    const QVector3D tangent = object3d_axis_vector((d.axis + 1) % 3);
    if (have_origin &&
        object3d_view_point(base_center + tangent * kProbe, tangent_view))
        tangent_pixels = QLineF(origin_view, tangent_view).length();
    const QPointF delta = view_point - d.height_start_view;
    double pulled = 0.0;
    /* How directly the normal faces the viewer at the base. */
    bool faces_viewer = false;
    if (have_origin) {
        const auto projection = projection_title();
        QVector3D ray_origin, ray_direction;
        if (projection &&
            fxm::transform3d::canvas_world_ray(
                *projection, view_to_canvas(origin_view), playhead_, ray_origin,
                ray_direction, object3d_camera_id()) &&
            ray_direction.lengthSquared() > 1.0e-12f) {
            faces_viewer = std::abs(QVector3D::dotProduct(
                               d.normal, ray_direction.normalized())) > 0.8f;
        }
    }
    const bool follow_axis = !faces_viewer && axis_length2 > 64.0;
    if (follow_axis) {
        pulled = QPointF::dotProduct(delta, axis_screen) / axis_length2 * kProbe;
    } else {
        const double world_per_pixel =
            tangent_pixels > 1.0e-3 ? kProbe / tangent_pixels : 1.0;
        pulled = -delta.y() * world_per_pixel;
    }
    d.height = std::max(kObject3DMinimumSide, d.height_start + pulled);
}

bool CanvasPreview::update_object3d_draw(QMouseEvent *ev)
{
    if (!ev || active_tool_ != CanvasTool::Object3D ||
        object3d_draw_.phase == Object3DDrawState::Phase::Idle)
        return false;
    if (object3d_draw_.phase == Object3DDrawState::Phase::Base) {
        QVector3D hit;
        if (object3d_pick_plane(ev->position(), hit)) {
            object3d_draw_.square = ev->modifiers().testFlag(Qt::ShiftModifier);
            if (object3d_draw_.square) {
                /* Equal sides, in the direction the mouse went. */
                const int a = (object3d_draw_.axis + 1) % 3;
                const int b = (object3d_draw_.axis + 2) % 3;
                const QVector3D delta = hit - object3d_draw_.base_start;
                const float da = object3d_component(delta, a);
                const float db = object3d_component(delta, b);
                const float side = std::max(std::abs(da), std::abs(db));
                object3d_set_component(hit, a, object3d_component(object3d_draw_.base_start, a) +
                                                   (da < 0.0f ? -side : side));
                object3d_set_component(hit, b, object3d_component(object3d_draw_.base_start, b) +
                                                   (db < 0.0f ? -side : side));
            }
            object3d_draw_.base_end = hit;
        }
    } else {
        update_object3d_height(ev->position(), ev->modifiers());
    }
    gpu_overlay_dirty_ = true;
    invalidate_canvas_overlay_caches();
    update();
    ev->accept();
    return true;
}

bool CanvasPreview::finish_object3d_draw(QMouseEvent *ev)
{
    if (!ev || ev->button() != Qt::LeftButton ||
        active_tool_ != CanvasTool::Object3D ||
        object3d_draw_.phase != Object3DDrawState::Phase::Base)
        return false;
    update_object3d_draw(ev);
    Object3DDrawState &d = object3d_draw_;
    const bool dragged =
        QLineF(d.press_view, ev->position()).length() >= kObject3DDragThreshold;
    const QVector3D extent = d.base_end - d.base_start;
    const double side_a = std::abs(object3d_component(extent, (d.axis + 1) % 3));
    const double side_b = std::abs(object3d_component(extent, (d.axis + 2) % 3));
    if (!dragged || side_a < kObject3DMinimumSide || side_b < kObject3DMinimumSide) {
        commit_object3d_draw(false);
    } else if (object3d_tool_primitive_ == Object3DPrimitive::Plane ||
               (object3d_tool_primitive_ == Object3DPrimitive::CurvedScreen && d.axis != 1)) {
        /* A screen stands upright: only from above is its height missing. */
        d.height = kObject3DMinimumSide;
        commit_object3d_draw(true);
    } else if (object3d_tool_primitive_ == Object3DPrimitive::Custom) {
        /* The model's own depth along the pulled axis, at the scale the base
         * gave its other sides. */
        const QVector3D model = object3d_tool_model_size_;
        const int a = (d.axis + 1) % 3, b = (d.axis + 2) % 3;
        const double model_a = std::max(1.0e-6f, object3d_component(model, a));
        const double model_b = std::max(1.0e-6f, object3d_component(model, b));
        const double model_n = object3d_component(model, d.axis);
        const double scale = (side_a / model_a + side_b / model_b) * 0.5;
        d.height = std::max(kObject3DMinimumSide,
                            model_n > 1.0e-6 ? model_n * scale
                                             : std::max(side_a, side_b));
        commit_object3d_draw(true);
    } else {
        d.phase = Object3DDrawState::Phase::Height;
        d.height_start_view = ev->position();
        /* Start from a shallow solid so the pull is visible at once. */
        d.height_start = std::max(kObject3DMinimumSide,
                                  std::min(side_a, side_b) * 0.05);
        d.height = d.height_start;
        setCursor(Qt::SizeVerCursor);
        gpu_overlay_dirty_ = true;
        invalidate_canvas_overlay_caches();
        update();
    }
    ev->accept();
    return true;
}

void CanvasPreview::object3d_draw_box(QVector3D &center, QVector3D &size) const
{
    const Object3DDrawState &d = object3d_draw_;
    const QVector3D lo(std::min(d.base_start.x(), d.base_end.x()),
                       std::min(d.base_start.y(), d.base_end.y()),
                       std::min(d.base_start.z(), d.base_end.z()));
    const QVector3D hi(std::max(d.base_start.x(), d.base_end.x()),
                       std::max(d.base_start.y(), d.base_end.y()),
                       std::max(d.base_start.z(), d.base_end.z()));
    size = hi - lo;
    object3d_set_component(size, d.axis, static_cast<float>(d.height));
    center = (lo + hi) * 0.5f + d.normal * static_cast<float>(d.height * 0.5);
}

void CanvasPreview::commit_object3d_draw(bool has_size)
{
    QVector3D center, size;
    object3d_draw_box(center, size);
    if (!has_size)
        center = object3d_draw_.base_start;
    const int axis = object3d_draw_.axis;
    const Object3DPrimitive primitive = object3d_tool_primitive_;
    object3d_draw_ = Object3DDrawState{};
    setCursor(Qt::CrossCursor);
    gpu_overlay_dirty_ = true;
    invalidate_canvas_overlay_caches();
    update();
    emit object3d_drawn(primitive, center, size, axis, has_size);
}

void CanvasPreview::draw_object3d_preview(QPainter &p)
{
    if (active_tool_ != CanvasTool::Object3D ||
        object3d_draw_.phase == Object3DDrawState::Phase::Idle)
        return;
    const Object3DDrawState &d = object3d_draw_;
    QVector3D center, size;
    object3d_draw_box(center, size);
    if (d.phase == Object3DDrawState::Phase::Base)
        object3d_set_component(size, d.axis, 0.0f);
    const int a = (d.axis + 1) % 3, b = (d.axis + 2) % 3;
    const QVector3D ua = object3d_axis_vector(a) * (object3d_component(size, a) * 0.5f);
    const QVector3D ub = object3d_axis_vector(b) * (object3d_component(size, b) * 0.5f);
    const float height = object3d_component(size, d.axis);
    const QVector3D base = d.phase == Object3DDrawState::Phase::Base
        ? center : center - d.normal * (height * 0.5f);
    const QVector3D top = base + d.normal * height;

    auto outline = [&](const QVector3D &middle, double scale, bool round) {
        QPolygonF polygon;
        constexpr int kSteps = 48;
        const int steps = round ? kSteps : 4;
        for (int i = 0; i <= steps; ++i) {
            QVector3D point;
            if (round) {
                const double angle = 6.283185307179586 * i / steps;
                point = middle + ua * static_cast<float>(std::cos(angle) * scale) +
                        ub * static_cast<float>(std::sin(angle) * scale);
            } else {
                const float sa = (i == 1 || i == 2) ? 1.0f : -1.0f;
                const float sb = (i == 2 || i == 3) ? 1.0f : -1.0f;
                point = middle + (ua * sa + ub * sb) * static_cast<float>(scale);
            }
            QPointF view;
            if (!object3d_view_point(point, view))
                return QPolygonF();
            polygon << view;
        }
        return polygon;
    };
    auto line = [&](const QVector3D &from, const QVector3D &to) {
        QPointF a_view, b_view;
        if (object3d_view_point(from, a_view) && object3d_view_point(to, b_view))
            p.drawLine(a_view, b_view);
    };

    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    const QColor accent = palette().color(QPalette::Highlight);
    QPen guide(QColor(255, 255, 255, 150), 1.0, Qt::DashLine);
    guide.setCosmetic(true);
    QPen solid(accent, 2.0);
    solid.setCosmetic(true);
    const bool round = object3d_primitive_is_round(object3d_tool_primitive_);
    const bool pulled = d.phase == Object3DDrawState::Phase::Height;

    /* Bounding box, dashed. */
    p.setPen(guide);
    p.setBrush(Qt::NoBrush);
    p.drawPolyline(outline(base, 1.0, false));
    if (pulled) {
        p.drawPolyline(outline(top, 1.0, false));
        for (const QVector3D &corner : {ua + ub, ua - ub, -ua + ub, -ua - ub})
            line(base + corner, top + corner);
    }

    /* The shape itself. */
    p.setPen(solid);
    QColor fill = accent;
    fill.setAlpha(40);
    p.setBrush(fill);
    p.drawPolygon(outline(base, 1.0, round));
    p.setBrush(Qt::NoBrush);
    if (pulled) {
        switch (object3d_tool_primitive_) {
        case Object3DPrimitive::Cube:
            p.drawPolyline(outline(top, 1.0, false));
            for (const QVector3D &corner : {ua + ub, ua - ub, -ua + ub, -ua - ub})
                line(base + corner, top + corner);
            break;
        case Object3DPrimitive::Cylinder:
            p.drawPolyline(outline(top, 1.0, true));
            for (const QVector3D &edge : {ua, -ua, ub, -ub})
                line(base + edge, top + edge);
            break;
        case Object3DPrimitive::Cone:
        case Object3DPrimitive::Pyramid: {
            const bool cone = object3d_tool_primitive_ == Object3DPrimitive::Cone;
            for (const QVector3D &edge : cone
                     ? std::initializer_list<QVector3D>{ua, -ua, ub, -ub}
                     : std::initializer_list<QVector3D>{ua + ub, ua - ub, -ua + ub, -ua - ub})
                line(base + edge, top);
            break;
        }
        case Object3DPrimitive::Sphere:
        case Object3DPrimitive::Torus:
            p.drawPolyline(outline((base + top) * 0.5f, 1.0, true));
            p.drawPolyline(outline(top, 1.0, true));
            break;
        default:
            break;
        }
    }

    /* Dimensions next to the cursor side of the base. */
    QPointF label_anchor;
    if (object3d_view_point(pulled ? top + ua + ub : base + ua + ub, label_anchor)) {
        const QString text = pulled
            ? QStringLiteral("%1 × %2 × %3")
                  .arg(object3d_component(size, a), 0, 'f', 0)
                  .arg(object3d_component(size, b), 0, 'f', 0)
                  .arg(height, 0, 'f', 0)
            : QStringLiteral("%1 × %2")
                  .arg(object3d_component(size, a), 0, 'f', 0)
                  .arg(object3d_component(size, b), 0, 'f', 0);
        const QFontMetricsF metrics(font());
        QRectF box(label_anchor + QPointF(10.0, -24.0),
                   QSizeF(metrics.horizontalAdvance(text) + 12.0, metrics.height() + 6.0));
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(20, 20, 24, 210));
        p.drawRoundedRect(box, 3.0, 3.0);
        p.setPen(QColor(240, 240, 240));
        p.drawText(box, Qt::AlignCenter, text);
    }
    p.restore();
}

/* Clip-space position of the layer's solid, as a centre and the half sizes of
 * its box. A unit mesh vertex v maps to center + sum(axes[i] * 2 v[i]). */
bool CanvasPreview::object3d_clip_basis(const Layer &layer, QVector4D &center,
                                        QVector4D (&axes)[3]) const
{
    const auto title = projection_title();
    if (!title || layer.type != LayerType::Object3D)
        return false;
    const QRectF box = layer_local_rect(layer);
    const double local_time = std::clamp(
        playhead_ - layer.in_time, 0.0,
        std::max(0.0, layer.out_time - layer.in_time));
    const double depth = std::max(0.0001, fxm::object3d::layer_mesh_depth(
        layer, box.width(), box.height(),
        layer.geometry_extrusion_depth.evaluate(local_time)));
    const double front_z =
        fxm::transform3d::layer_extrusion_front_z(layer, depth);
    const QVector3D middle(static_cast<float>(box.center().x()),
                           static_cast<float>(box.center().y()),
                           static_cast<float>(front_z + depth * 0.5));
    const QVector3D half[3] = {
        QVector3D(static_cast<float>(box.width() * 0.5), 0.0f, 0.0f),
        QVector3D(0.0f, static_cast<float>(box.height() * 0.5), 0.0f),
        QVector3D(0.0f, 0.0f, static_cast<float>(depth * 0.5))};
    /* A point behind the camera reports failure but still carries its clip
     * coordinates, which is what the basis needs. */
    center = QVector4D(0.0f, 0.0f, 0.0f, 0.0f);
    fxm::transform3d::layer_local_clip_point(*title, layer, playhead_, middle,
                                             center);
    for (int i = 0; i < 3; ++i) {
        QVector4D end = center;
        fxm::transform3d::layer_local_clip_point(*title, layer, playhead_,
                                                 middle + half[i], end);
        axes[i] = end - center;
    }
    return true;
}

QPointF CanvasPreview::object3d_clip_to_view(const QVector4D &clip) const
{
    const auto title = projection_title();
    const double w = static_cast<double>(clip.w());
    return canvas_to_view(QPointF(
        (clip.x() / w + 1.0) * 0.5 * std::max(1, title->width),
        (1.0 - clip.y() / w) * 0.5 * std::max(1, title->height)));
}

void CanvasPreview::object3d_bounding_cube(const Layer &layer,
                                           QVector<QLineF> &edges,
                                           QPolygonF &hull) const
{
    edges.clear();
    hull.clear();
    QVector4D center;
    QVector4D axes[3];
    if (!object3d_clip_basis(layer, center, axes))
        return;

    constexpr float kNearW = 0.01f;
    QVector4D corners[8];
    for (int i = 0; i < 8; ++i)
        corners[i] = center + axes[0] * ((i & 1) ? 1.0f : -1.0f) +
                     axes[1] * ((i & 2) ? 1.0f : -1.0f) +
                     axes[2] * ((i & 4) ? 1.0f : -1.0f);

    std::vector<QPointF> points;
    for (int i = 0; i < 8; ++i) {
        for (int bit = 1; bit < 8; bit <<= 1) {
            if (i & bit)
                continue;
            QVector4D a = corners[i];
            QVector4D b = corners[i | bit];
            if (a.w() < kNearW && b.w() < kNearW)
                continue;
            if (a.w() < kNearW)
                a += (b - a) * ((kNearW - a.w()) / (b.w() - a.w()));
            if (b.w() < kNearW)
                b += (a - b) * ((kNearW - b.w()) / (a.w() - b.w()));
            const QLineF edge(object3d_clip_to_view(a),
                              object3d_clip_to_view(b));
            edges.push_back(edge);
            points.push_back(edge.p1());
            points.push_back(edge.p2());
        }
    }

    /* Silhouette of the cube, for the bounds of a multiple selection. */
    std::sort(points.begin(), points.end(),
              [](const QPointF &a, const QPointF &b) {
                  return a.x() < b.x() || (a.x() == b.x() && a.y() < b.y());
              });
    if (points.size() < 3)
        return;
    auto turn = [](const QPointF &o, const QPointF &a, const QPointF &b) {
        return (a.x() - o.x()) * (b.y() - o.y()) -
               (a.y() - o.y()) * (b.x() - o.x());
    };
    std::vector<QPointF> chain;
    for (int pass = 0; pass < 2; ++pass) {
        const std::size_t floor = chain.size();
        for (std::size_t n = 0; n < points.size(); ++n) {
            const QPointF &p = points[pass ? points.size() - 1 - n : n];
            while (chain.size() >= floor + 2 &&
                   turn(chain[chain.size() - 2], chain.back(), p) <= 0.0)
                chain.pop_back();
            chain.push_back(p);
        }
        chain.pop_back();
    }
    for (const QPointF &p : chain)
        hull << p;
}

/* True when the pointer is on the object itself: any triangle of its mesh, as
 * projected. `depth` receives the nearest hit, smaller being closer. */
bool CanvasPreview::object3d_contains(const Layer &layer,
                                      const QPointF &view_pt,
                                      double *depth) const
{
    QVector<QLineF> edges;
    QPolygonF hull;
    object3d_bounding_cube(layer, edges, hull);
    if (hull.size() < 3 || !hull.boundingRect().contains(view_pt))
        return false;
    const auto mesh = fxm::object3d::layer_unit_mesh(layer);
    QVector4D center;
    QVector4D axes[3];
    if (!mesh || !object3d_clip_basis(layer, center, axes))
        return false;

    struct Projected {
        QPointF view;
        float depth = 0.0f;
        bool visible = false;
    };
    std::vector<Projected> projected(mesh->vertices.size());
    for (std::size_t i = 0; i < projected.size(); ++i) {
        const fxm::object3d::Vertex &v = mesh->vertices[i];
        const QVector4D clip = center + axes[0] * (2.0f * v.x) +
                               axes[1] * (2.0f * v.y) +
                               axes[2] * (2.0f * v.z);
        if (clip.w() <= 0.01f)
            continue;
        projected[i] = {object3d_clip_to_view(clip), clip.z() / clip.w(), true};
    }

    bool hit = false;
    double nearest = std::numeric_limits<double>::max();
    for (std::size_t i = 0; i + 2 < mesh->indices.size(); i += 3) {
        const Projected &a = projected[mesh->indices[i]];
        const Projected &b = projected[mesh->indices[i + 1]];
        const Projected &c = projected[mesh->indices[i + 2]];
        if (!a.visible || !b.visible || !c.visible)
            continue;
        const QPointF ab = b.view - a.view;
        const QPointF ac = c.view - a.view;
        const double area = ab.x() * ac.y() - ab.y() * ac.x();
        if (std::abs(area) < 1.0e-9)
            continue;
        const QPointF ap = view_pt - a.view;
        const double s = (ap.x() * ac.y() - ap.y() * ac.x()) / area;
        const double t = (ab.x() * ap.y() - ab.y() * ap.x()) / area;
        if (s < 0.0 || t < 0.0 || s + t > 1.0)
            continue;
        hit = true;
        nearest = std::min(nearest, a.depth + s * (b.depth - a.depth) +
                                        t * (c.depth - a.depth));
        if (!depth)
            break;
    }
    if (hit && depth)
        *depth = nearest;
    return hit;
}
