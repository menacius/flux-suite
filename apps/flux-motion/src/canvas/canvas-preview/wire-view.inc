/* What the editor draws of the scene's objects over the picture (lights,
 * cameras, empties and the transform gizmo): lines and small solids with a
 * place in the scene, seen through the camera of the view. Drawn, and picked,
 * as Blender does. */
namespace {

/* Blender's colours: the axes, and the outline of what is chosen. */
static const QColor kWireColor(214, 214, 214);
static const QColor kWireHoverColor(255, 255, 255);
static const QColor kWireActiveColor(255, 160, 40);
static const QColor kWireSelectedColor(237, 87, 0);

struct WireLine {
    std::vector<QVector3D> points;
    bool closed = false;
    bool dashed = false;
    double width = 1.25;
};

class WireView {
public:
    WireView(const Title &title, double time, const std::string &camera_id,
             double view_scale, std::function<QPointF(const QPointF &)> to_view)
        : to_view_(std::move(to_view)), width_(std::max(1, title.width)),
          height_(std::max(1, title.height)), view_scale_(std::max(0.0001, view_scale))
    {
        if (!fxm::transform3d::camera_render_state(title, time, state_, camera_id))
            return;
        clip_ = state_.projection_matrix * state_.view;
        const QMatrix4x4 world = state_.view.inverted(&valid_);
        eye_ = world.map(QVector3D());
        right_ = world.mapVector(QVector3D(1.0f, 0.0f, 0.0f)).normalized();
        up_ = world.mapVector(QVector3D(0.0f, 1.0f, 0.0f)).normalized();
        back_ = world.mapVector(QVector3D(0.0f, 0.0f, 1.0f)).normalized();
    }

    bool valid() const { return valid_; }
    bool perspective() const { return state_.projection == CameraProjection::Perspective; }
    QVector3D right() const { return right_; }
    QVector3D up() const { return up_; }

    /* Unit, from a point of the scene to the eye. */
    QVector3D to_eye(const QVector3D &point) const
    {
        const QVector3D away = eye_ - point;
        return perspective() && away.lengthSquared() > 1.0e-10f ? away.normalized() : back_;
    }
    /* How far in front of the eye it is. */
    double depth(const QVector3D &point) const { return -state_.view.map(point).z(); }

    bool point(const QVector3D &world, QPointF &view) const
    {
        const QVector4D clip = clip_ * QVector4D(world, 1.0f);
        if (clip.w() <= kNear)
            return false;
        view = on_view(clip);
        return std::isfinite(view.x()) && std::isfinite(view.y());
    }

    /* The part of the line in front of the eye. */
    bool line(const QVector3D &a, const QVector3D &b, QLineF &view) const
    {
        QVector4D p = clip_ * QVector4D(a, 1.0f), q = clip_ * QVector4D(b, 1.0f);
        if (p.w() <= kNear && q.w() <= kNear)
            return false;
        if (p.w() <= kNear)
            p += (q - p) * ((kNear - p.w()) / (q.w() - p.w()));
        else if (q.w() <= kNear)
            q += (p - q) * ((kNear - q.w()) / (p.w() - q.w()));
        view = QLineF(on_view(p), on_view(q));
        /* A line of the painter as long as it takes to leave the picture. */
        const double reach = 20000.0;
        const QRectF bounds(-reach, -reach, reach * 2.0, reach * 2.0);
        return std::isfinite(view.dx()) && std::isfinite(view.dy()) && clipped(view, bounds);
    }

    /* The length in the scene that is one pixel of the view there. */
    double pixel(const QVector3D &world) const
    {
        const double w = (clip_ * QVector4D(world, 1.0f)).w();
        const double scale = std::abs(static_cast<double>(state_.projection_matrix(1, 1))) *
                             height_ * 0.5 * view_scale_;
        return std::max(1.0e-9, w) / std::max(1.0e-9, scale);
    }

    void draw(QPainter &p, const std::vector<WireLine> &lines, const QColor &color,
              double extra_width = 0.0) const
    {
        /* A dark edge keeps them readable over any picture. */
        for (const bool edge : {true, false}) {
            for (const WireLine &wire : lines) {
                QPainterPath path;
                QPointF end;
                bool open = false;
                each_segment(wire, [&](const QVector3D &a, const QVector3D &b) {
                    QLineF part;
                    if (!line(a, b, part)) {
                        open = false;
                        return;
                    }
                    if (!open || QLineF(end, part.p1()).length() > 0.01)
                        path.moveTo(part.p1());
                    path.lineTo(part.p2());
                    end = part.p2();
                    open = true;
                });
                const double width = wire.width + extra_width;
                QPen pen(edge ? QColor(0, 0, 0, 120) : color, edge ? width + 1.6 : width,
                         Qt::SolidLine, edge ? Qt::FlatCap : Qt::RoundCap, Qt::RoundJoin);
                if (wire.dashed) {
                    pen.setCapStyle(Qt::FlatCap);
                    pen.setDashPattern({4.0 / pen.widthF(), 3.0 / pen.widthF()});
                }
                pen.setCosmetic(true);
                p.setPen(pen);
                p.setBrush(Qt::NoBrush);
                p.drawPath(path);
            }
        }
    }

    bool hit(const std::vector<WireLine> &lines, const QPointF &view_point, double distance) const
    {
        bool found = false;
        for (const WireLine &wire : lines)
            each_segment(wire, [&](const QVector3D &a, const QVector3D &b) {
                QLineF part;
                if (found || !line(a, b, part))
                    return;
                const QPointF along = part.p2() - part.p1(), to = view_point - part.p1();
                const double length2 = QPointF::dotProduct(along, along);
                const double t = length2 > 1.0e-9
                    ? std::clamp(QPointF::dotProduct(to, along) / length2, 0.0, 1.0) : 0.0;
                found = QLineF(view_point, part.p1() + along * t).length() <= distance;
            });
        return found;
    }

private:
    static constexpr float kNear = 0.05f;

    template <class F> static void each_segment(const WireLine &wire, F f)
    {
        for (std::size_t i = 1; i < wire.points.size(); ++i)
            f(wire.points[i - 1], wire.points[i]);
        if (wire.closed && wire.points.size() > 2)
            f(wire.points.back(), wire.points.front());
    }

    static bool clipped(QLineF &line, const QRectF &bounds)
    {
        double from = 0.0, to = 1.0;
        const double p[] = {-line.dx(), line.dx(), -line.dy(), line.dy()};
        const double q[] = {line.x1() - bounds.left(), bounds.right() - line.x1(),
                            line.y1() - bounds.top(), bounds.bottom() - line.y1()};
        for (int i = 0; i < 4; ++i) {
            if (p[i] == 0.0) {
                if (q[i] < 0.0)
                    return false;
            } else if (p[i] < 0.0) {
                from = std::max(from, q[i] / p[i]);
            } else {
                to = std::min(to, q[i] / p[i]);
            }
        }
        if (from > to)
            return false;
        line = QLineF(line.pointAt(from), line.pointAt(to));
        return true;
    }

    QPointF on_view(const QVector4D &clip) const
    {
        const double w = clip.w();
        return to_view_(QPointF((clip.x() / w + 1.0) * 0.5 * width_,
                                (1.0 - clip.y() / w) * 0.5 * height_));
    }

    std::function<QPointF(const QPointF &)> to_view_;
    int width_, height_;
    double view_scale_;
    fxm::transform3d::CameraRenderState state_;
    QMatrix4x4 clip_;
    QVector3D eye_, right_, up_, back_;
    bool valid_ = false;
};

/* Two directions across an axis. */
static void wire_basis(const QVector3D &axis, QVector3D &a, QVector3D &b)
{
    const QVector3D other = std::abs(axis.y()) < 0.95f ? QVector3D(0.0f, 1.0f, 0.0f)
                                                       : QVector3D(1.0f, 0.0f, 0.0f);
    a = QVector3D::crossProduct(axis, other).normalized();
    b = QVector3D::crossProduct(axis, a).normalized();
}

static WireLine wire_circle(const QVector3D &center, const QVector3D &a, const QVector3D &b,
                            double radius, bool dashed = false, double width = 1.25)
{
    constexpr int kSides = 96;
    WireLine line;
    line.closed = true;
    line.dashed = dashed;
    line.width = width;
    line.points.reserve(kSides);
    for (int i = 0; i < kSides; ++i) {
        const double angle = 2.0 * M_PI * i / kSides;
        line.points.push_back(center + a * static_cast<float>(std::cos(angle) * radius) +
                              b * static_cast<float>(std::sin(angle) * radius));
    }
    return line;
}

/* The three great circles of a ball. */
static void wire_ball(std::vector<WireLine> &lines, const QVector3D &center,
                      const QVector3D (&axes)[3], double radius, bool dashed)
{
    for (int i = 0; i < 3; ++i)
        lines.push_back(wire_circle(center, axes[i], axes[(i + 1) % 3], radius, dashed, 1.0));
}

/* The two edges of a cone as they are seen; none when looking into it. */
static void wire_cone_edges(std::vector<WireLine> &lines, const WireView &view,
                            const QVector3D &apex, const QVector3D &axis,
                            const QVector3D &a, const QVector3D &b, double length, double radius)
{
    const QVector3D eye = view.to_eye(apex);
    const double slope = radius / std::max(1.0e-9, length);
    const double x = QVector3D::dotProduct(a, eye), y = QVector3D::dotProduct(b, eye);
    const double across = std::hypot(x, y), along = slope * QVector3D::dotProduct(axis, eye);
    if (across <= std::abs(along) || across < 1.0e-6)
        return;
    const double middle = std::atan2(y, x), open = std::acos(along / across);
    for (const double angle : {middle - open, middle + open})
        lines.push_back({{apex, apex + axis * static_cast<float>(length) +
                                    a * static_cast<float>(std::cos(angle) * radius) +
                                    b * static_cast<float>(std::sin(angle) * radius)}});
}

static QColor shaded(const QColor &color, double light)
{
    return QColor::fromRgbF(static_cast<float>(std::clamp(color.redF() * light, 0.0, 1.0)),
                            static_cast<float>(std::clamp(color.greenF() * light, 0.0, 1.0)),
                            static_cast<float>(std::clamp(color.blueF() * light, 0.0, 1.0)),
                            color.alphaF());
}

/* A solid cone, its base at `base`: the side, and the base when it is seen. */
static void draw_solid_cone(QPainter &p, const WireView &view, const QVector3D &base,
                            const QVector3D &axis, double length, double radius, const QColor &color)
{
    QVector3D a, b;
    wire_basis(axis, a, b);
    QPolygonF rim;
    for (const QVector3D &at : wire_circle(base, a, b, radius).points) {
        QPointF point;
        if (!view.point(at, point))
            return;
        rim << point;
    }
    QPointF tip;
    if (!view.point(base + axis * static_cast<float>(length), tip))
        return;
    p.setPen(Qt::NoPen);
    p.setBrush(color);
    QPainterPath side;
    side.setFillRule(Qt::WindingFill);
    /* The triangles from the rim to the tip cover the side from anywhere. */
    for (int i = 0; i < rim.size(); ++i) {
        QPolygonF face{tip, rim[i], rim[(i + 1) % rim.size()]};
        if ((face[1].x() - face[0].x()) * (face[2].y() - face[0].y()) -
                (face[1].y() - face[0].y()) * (face[2].x() - face[0].x()) < 0.0)
            std::swap(face[1], face[2]);
        side.addPolygon(face);
        side.closeSubpath();
    }
    p.drawPath(side);
    const bool base_seen = QVector3D::dotProduct(axis, view.to_eye(base)) < 0.0f;
    p.setBrush(base_seen ? shaded(color, 0.62) : color);
    p.drawPolygon(rim);
    if (!base_seen) {
        p.setBrush(color);
        p.drawPath(side);
    }
}

/* A solid cube with its three faces that are seen, each in its own shade. */
static void draw_solid_cube(QPainter &p, const WireView &view, const QVector3D &center,
                            const QVector3D (&axes)[3], double half, const QColor &color)
{
    static constexpr double kShade[] = {0.82, 1.0, 0.66};
    p.setPen(Qt::NoPen);
    for (int axis = 0; axis < 3; ++axis) {
        const float h = static_cast<float>(half);
        const float side = QVector3D::dotProduct(axes[axis], view.to_eye(center)) < 0.0f ? -h : h;
        const QVector3D face = center + axes[axis] * side;
        const QVector3D u = axes[(axis + 1) % 3] * h, v = axes[(axis + 2) % 3] * h;
        QPolygonF shape;
        for (const QVector3D &corner : {face - u - v, face + u - v, face + u + v, face - u + v}) {
            QPointF point;
            if (!view.point(corner, point))
                return;
            shape << point;
        }
        p.setBrush(shaded(color, kShade[axis]));
        p.drawPolygon(shape);
    }
}

} // namespace
