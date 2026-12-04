#include "editor-tool-icons.h"

#include "title-assets.h"
#include "title-localization.h"

namespace fxm::editor::tool_icons {
namespace {

const char *shape_icon_file(ShapeType shape_type)
{
    switch (shape_type) {
    case ShapeType::RoundedRectangle: return "shape-rounded-rectangle.svg";
    case ShapeType::Ellipse: return "shape-ellipse.svg";
    case ShapeType::Triangle: return "shape-triangle.svg";
    case ShapeType::Star: return "shape-star.svg";
    case ShapeType::Polygon: return "shape-polygon.svg";
    case ShapeType::Diamond: return "shape-diamond.svg";
    case ShapeType::Line: return "shape-line.svg";
    case ShapeType::Path: return "shape-path.svg";
    case ShapeType::Rectangle:
    default: return "shape-rectangle.svg";
    }
}

} // namespace

QString shape_display_name(ShapeType shape_type)
{
    switch (shape_type) {
    case ShapeType::RoundedRectangle: return fxm_tr("OBSTitles.RoundedRectangle");
    case ShapeType::Ellipse: return fxm_tr("OBSTitles.Ellipse");
    case ShapeType::Triangle: return fxm_tr("OBSTitles.Triangle");
    case ShapeType::Star: return fxm_tr("OBSTitles.Star");
    case ShapeType::Polygon: return fxm_tr("OBSTitles.Polygon");
    case ShapeType::Diamond: return fxm_tr("OBSTitles.Diamond");
    case ShapeType::Line: return fxm_tr("OBSTitles.Line");
    case ShapeType::Path: return fxm_tr("OBSTitles.Path");
    case ShapeType::Rectangle:
    default: return fxm_tr("OBSTitles.Rectangle");
    }
}

QIcon shape_tool_icon(ShapeType shape_type)
{
    return fxm_icon(shape_icon_file(shape_type));
}

QIcon cursor_tool_icon()
{
    return fxm_icon("tool-select.svg");
}

QIcon direct_selection_tool_icon()
{
    return fxm_icon("tool-direct-select.svg");
}

QIcon free_transform_tool_icon()
{
    return fxm_icon("free-transform.svg");
}

QIcon pen_tool_icon()
{
    return fxm_icon("pen-nib.svg");
}

QIcon gradient_tool_icon()
{
    return fxm_icon("tool-gradient.svg");
}

QString text_tool_display_name(LayerType type)
{
    if (type == LayerType::Clock)
        return fxm_tr("OBSTitles.Clock");
    if (type == LayerType::Ticker)
        return fxm_tr("OBSTitles.Ticker");
    return fxm_tr("OBSTitles.Text");
}

QIcon text_tool_icon(LayerType type)
{
    if (type == LayerType::Clock)
        return fxm_icon("layer-type-clock.svg");
    if (type == LayerType::Ticker)
        return fxm_icon("layer-type-ticker.svg");
    return fxm_icon("layer-type-text.svg");
}

} // namespace fxm::editor::tool_icons
