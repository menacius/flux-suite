/* Preview of an Auto Styling rule set: paints an already evaluated rich-text
 * document (see rich_text_effective_document_for_editor) scaled to fit, with
 * the ranges matched by the selected rule highlighted behind the glyphs. It is
 * a QTextDocument approximation of the GPU renderer: fills, gradients,
 * outlines and character formatting, but no layer effects. */
class AutoStylePreviewWidget final : public QWidget {
public:
    explicit AutoStylePreviewWidget(QWidget *parent = nullptr) : QWidget(parent)
    {
        setMinimumHeight(130);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    }

    void set_content(RichTextDocument document,
                     std::vector<std::pair<size_t, size_t>> highlights)
    {
        document_ = std::move(document);
        highlights_ = std::move(highlights);
        update();
    }

    const RichTextDocument &document() const { return document_; }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::TextAntialiasing);

        QPainterPath frame;
        frame.addRoundedRect(QRectF(rect()), 6.0, 6.0);
        painter.setClipPath(frame);
        constexpr int kTile = 12;
        for (int y = 0; y < height(); y += kTile)
            for (int x = 0; x < width(); x += kTile)
                painter.fillRect(x, y, kTile, kTile,
                                 ((x + y) / kTile) % 2 ? QColor(58, 60, 66)
                                                       : QColor(50, 52, 57));

        if (document_.plain_text.empty()) {
            painter.setPen(QColor(190, 192, 198));
            painter.drawText(rect(), Qt::AlignCenter,
                             QStringLiteral("Type sample text to see the preview"));
            return;
        }

        bool has_stroke = false;
        QTextDocument layout;
        build(layout, Pass::Highlight, QRectF(), &has_stroke);
        const QSizeF size = layout.size();
        if (size.width() <= 0.0 || size.height() <= 0.0)
            return;
        constexpr double kPadding = 14.0;
        const double scale = std::min(
            {1.0, std::max(1.0, width() - 2.0 * kPadding) / size.width(),
             std::max(1.0, height() - 2.0 * kPadding) / size.height()});
        painter.translate((width() - size.width() * scale) * 0.5,
                          (height() - size.height() * scale) * 0.5);
        painter.scale(scale, scale);
        layout.drawContents(&painter);

        const QRectF bounds(QPointF(0.0, 0.0), size);
        if (has_stroke) {
            QTextDocument stroke;
            build(stroke, Pass::Stroke, bounds, nullptr);
            stroke.drawContents(&painter);
        }
        QTextDocument fill;
        build(fill, Pass::Fill, bounds, nullptr);
        fill.drawContents(&painter);
    }

private:
    enum class Pass { Highlight, Stroke, Fill };

    static QBrush fill_brush(const RichTextFill &fill, const QRectF &bounds,
                             double opacity)
    {
        if (fill.type != 1) {
            QColor color = rich_text_color_from_argb(fill.color);
            color.setAlphaF(std::clamp(color.alphaF() * opacity, 0.0, 1.0));
            return QBrush(color);
        }
        return make_gradient_brush(
            fill.gradient_type, fill.gradient_spread, bounds,
            std::clamp(fill.gradient_opacity * opacity, 0.0, 1.0),
            fill.gradient_center_x, fill.gradient_center_y,
            fill.gradient_focal_x, fill.gradient_focal_y, fill.gradient_scale,
            fill.gradient_angle, fill.gradient_start_pos,
            fill.gradient_start_color, fill.gradient_start_opacity,
            fill.gradient_end_pos, fill.gradient_end_color,
            fill.gradient_end_opacity, fill.gradient_stops);
    }

    void build(QTextDocument &out, Pass pass, const QRectF &bounds,
               bool *has_stroke) const
    {
        const QString text = QString::fromUtf8(
            document_.plain_text.data(),
            static_cast<int>(document_.plain_text.size()));
        out.setDocumentMargin(0.0);
        out.setPlainText(text);
        const EditorQtUtf8PositionMap positions(text);

        std::vector<size_t> breaks{0, document_.plain_text.size()};
        for (const auto &range : document_.ranges) {
            breaks.push_back(range.start);
            breaks.push_back(range.start + range.length);
        }
        for (const auto &range : highlights_) {
            breaks.push_back(range.first);
            breaks.push_back(range.second);
        }
        std::sort(breaks.begin(), breaks.end());
        breaks.erase(std::unique(breaks.begin(), breaks.end()), breaks.end());

        for (size_t i = 0; i + 1 < breaks.size(); ++i) {
            const size_t start = breaks[i];
            if (start >= document_.plain_text.size())
                break;
            const RichTextCharFormat format = rich_text_format_at(document_, start);
            QTextCharFormat style = qtext_format_from_rich_text_format(format, 1.0);
            style.setForeground(QColor(0, 0, 0, 0));
            const bool stroked = format.stroke.enabled && format.stroke.width > 0.0f;
            if (has_stroke)
                *has_stroke = *has_stroke || stroked;
            if (pass == Pass::Highlight) {
                for (const auto &range : highlights_) {
                    if (start >= range.first && start < range.second)
                        style.setBackground(QColor(255, 196, 0, 70));
                }
            } else if (pass == Pass::Stroke && stroked) {
                const double width = format.stroke.alignment == 1
                    ? format.stroke.width : format.stroke.width * 2.0;
                QPen pen(fill_brush(format.stroke.fill, bounds, format.stroke.opacity),
                         width);
                pen.setJoinStyle(format.stroke.join_style == 1 ? Qt::RoundJoin
                                 : format.stroke.join_style == 2 ? Qt::BevelJoin
                                                                 : Qt::MiterJoin);
                style.setTextOutline(pen);
            } else if (pass == Pass::Fill) {
                style.setForeground(fill_brush(format.fill, bounds, 1.0));
            }
            QTextCursor cursor(&out);
            set_qtext_range_from_rich_range(cursor, text, positions, start,
                                            breaks[i + 1] - start);
            cursor.mergeCharFormat(style);
        }

        const int align = document_.default_paragraph_format.align_h;
        QTextOption option = out.defaultTextOption();
        option.setAlignment(rich_text_qt_alignment(align >= 3 ? 0 : align));
        option.setWrapMode(QTextOption::NoWrap);
        out.setDefaultTextOption(option);
        out.setTextWidth(-1);
        out.setTextWidth(out.idealWidth());
    }

    RichTextDocument document_;
    std::vector<std::pair<size_t, size_t>> highlights_;
};
