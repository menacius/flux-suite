#pragma once

#include "layer-model.h"
#include "title-localization.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QFontDatabase>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QStringList>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <vector>
#include "fxm-theme-style.h"

/* The quick ways of authoring a native chart: ready-made looks, and editing
 * the static data as one table of text that pastes straight from a sheet. */
namespace fxm::ui {

enum class ChartStyle { Dark, Light, Minimal };

inline void apply_chart_style(Layer &layer, ChartStyle style)
{
    const bool light = style == ChartStyle::Light;
    layer.chart_background_enabled = style != ChartStyle::Minimal;
    layer.chart_background_color = light ? 0xFFFFFFFFu : 0xF0111827u;
    layer.chart_label_color = light ? 0xFF1F2937u : 0xFFF3F4F6u;
    layer.chart_grid_color = light ? 0x1F111827u : 0x24FFFFFFu;
    layer.chart_axis_color = light ? 0x66111827u : 0x66FFFFFFu;
    layer.chart_grid_enabled = style != ChartStyle::Minimal;
    layer.chart_axes_enabled = false;
    layer.chart_axis_labels_enabled = true;
    layer.chart_data_labels_enabled = true;
    layer.chart_smooth_lines = true;
    layer.chart_corner_radius.static_value = 10.0;
}

inline uint32_t chart_series_palette(std::size_t index)
{
    static constexpr uint32_t palette[] = {
        0xFF6366F1u, 0xFF22D3EEu, 0xFFF59E0Bu, 0xFFF43F5Eu,
        0xFF10B981u, 0xFFA855F7u, 0xFF3B82F6u, 0xFFEAB308u};
    return palette[index % (sizeof(palette) / sizeof(palette[0]))];
}

/* Tab separated, as copied from a spreadsheet: a header row with the series
 * names, then one row per category. */
inline QString chart_data_to_text(const Layer &layer)
{
    QStringList header{QStringLiteral("Category")};
    for (const ChartSeries &series : layer.chart_series)
        header << QString::fromStdString(series.name);
    std::vector<std::string> categories;
    for (const ChartValue &value : layer.chart_values)
        if (std::find(categories.begin(), categories.end(), value.category) == categories.end())
            categories.push_back(value.category);
    QStringList lines{header.join(QLatin1Char('\t'))};
    for (const std::string &category : categories) {
        QStringList cells{QString::fromStdString(category)};
        for (const ChartSeries &series : layer.chart_series) {
            QString cell;
            for (const ChartValue &value : layer.chart_values)
                if (value.category == category &&
                    (value.series_id == series.id || value.series_id == series.name)) {
                    cell = QString::number(value.value, 'g', 15);
                    break;
                }
            cells << cell;
        }
        lines << cells.join(QLatin1Char('\t'));
    }
    return lines.join(QLatin1Char('\n'));
}

/* Accepts tab, semicolon or comma separated text. With tabs or semicolons a
 * decimal comma is understood too. Returns false with a reason on bad input;
 * the layer is then left untouched. */
inline bool chart_data_from_text(Layer &layer, const QString &text, QString *error)
{
    QStringList lines;
    for (const QString &line : text.split(QLatin1Char('\n')))
        if (!line.trimmed().isEmpty())
            lines << line;
    if (lines.isEmpty()) {
        if (error) *error = QStringLiteral("Add at least one row, for example: Athens; 42");
        return false;
    }
    const QChar separator = lines.front().contains(QLatin1Char('\t')) ? QLatin1Char('\t')
        : lines.front().contains(QLatin1Char(';')) ? QLatin1Char(';') : QLatin1Char(',');
    const auto number = [separator](QString cell, bool *ok) {
        cell = cell.trimmed();
        if (separator != QLatin1Char(','))
            cell.replace(QLatin1Char(','), QLatin1Char('.'));
        const double result = cell.toDouble(ok);
        if (*ok && !std::isfinite(result))
            *ok = false;
        return result;
    };

    QStringList names;
    const QStringList first = lines.front().split(separator);
    if (first.size() < 2) {
        if (error) *error = fxm_tr("OBSTitles.EachRowNeedsANameAndA");
        return false;
    }
    /* A header names its series with words, or sits under a title cell such as
     * "Category" or "Month" — series called 2025, 2026 are numbers too. */
    bool first_is_number = false;
    number(first.at(1), &first_is_number);
    const QString corner = first.at(0).trimmed();
    static const QStringList titles{
        QString(), QStringLiteral("category"), QStringLiteral("name"),
        QStringLiteral("label"), QStringLiteral("month"), QStringLiteral("year"),
        QStringLiteral("quarter"), QStringLiteral("region"),
        QString::fromUtf8("κατηγορία"), QString::fromUtf8("όνομα"),
        QString::fromUtf8("μήνας"), QString::fromUtf8("έτος")};
    bool consecutive_years = first.size() > 2 && lines.size() > 1;
    for (int column = 1, previous = 0; consecutive_years && column < first.size(); ++column) {
        bool ok = false;
        const int year = first.at(column).trimmed().toInt(&ok);
        consecutive_years = ok && year >= 1900 && year <= 2100 &&
                            (column == 1 || year == previous + 1);
        previous = year;
    }
    if (!first_is_number || consecutive_years ||
        titles.contains(corner, Qt::CaseInsensitive)) {
        for (int column = 1; column < first.size(); ++column)
            names << first.at(column).trimmed();
        lines.removeFirst();
    } else {
        for (int column = 1; column < first.size(); ++column)
            names << (column - 1 < static_cast<int>(layer.chart_series.size())
                ? QString::fromStdString(layer.chart_series[column - 1].name)
                : fxm_tr("OBSTitles.Series").arg(column));
    }
    if (lines.isEmpty()) {
        if (error) *error = fxm_tr("OBSTitles.ThereIsAHeaderButNoData");
        return false;
    }

    std::vector<ChartSeries> series;
    for (int index = 0; index < names.size(); ++index) {
        ChartSeries item;
        if (index < static_cast<int>(layer.chart_series.size())) {
            item = layer.chart_series[index];
        } else {
            item.id = "series-" + std::to_string(index + 1);
            item.value_field = item.id;
            item.color = chart_series_palette(index);
            item.fill_color = item.color;
        }
        if (item.id.empty())
            item.id = "series-" + std::to_string(index + 1);
        item.name = names.at(index).toStdString();
        series.push_back(std::move(item));
    }

    std::vector<ChartValue> values;
    int serial = 0;
    for (int row = 0; row < lines.size(); ++row) {
        const QStringList cells = lines.at(row).split(separator);
        const std::string category = cells.front().trimmed().toStdString();
        for (int column = 1; column <= static_cast<int>(series.size()); ++column) {
            if (column >= cells.size() || cells.at(column).trimmed().isEmpty())
                continue;
            bool ok = false;
            const double parsed = number(cells.at(column), &ok);
            if (!ok) {
                if (error)
                    *error = QStringLiteral("“%1” in the row “%2” is not a number.")
                                 .arg(cells.at(column).trimmed(), cells.front().trimmed());
                return false;
            }
            ChartValue value;
            /* Keep per-value choices (colour, dock exposure) of surviving rows. */
            for (const ChartValue &old : layer.chart_values)
                if (old.category == category && old.series_id == series[column - 1].id) {
                    value = old;
                    break;
                }
            if (value.id.empty())
                value.id = "value-text-" + std::to_string(++serial);
            value.category = category;
            value.series_id = series[column - 1].id;
            value.value = parsed;
            values.push_back(std::move(value));
        }
    }
    if (values.empty()) {
        if (error) *error = fxm_tr("OBSTitles.NoValuesWereFound");
        return false;
    }
    layer.chart_series = std::move(series);
    layer.chart_values = std::move(values);
    return true;
}

/* Returns true when the layer's data was replaced. */
inline bool edit_chart_data_dialog(QWidget *parent, Layer &layer)
{
    QDialog dialog(parent);
    dialog.setWindowTitle(fxm_tr("OBSTitles.ChartData2"));
    dialog.resize(460, 380);
    auto *layout = new QVBoxLayout(&dialog);
    auto *hint = new QLabel(QStringLiteral(
        "Type or paste from a spreadsheet. The first row names the series, "
        "each following row is a category with its values. Columns are "
        "separated by Tab, ; or ,"), &dialog);
    hint->setWordWrap(true);
    layout->addWidget(hint);
    auto *editor = new QPlainTextEdit(&dialog);
    editor->setLineWrapMode(QPlainTextEdit::NoWrap);
    editor->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    editor->setTabStopDistance(120);
    editor->setPlainText(chart_data_to_text(layer));
    layout->addWidget(editor, 1);
    auto *status = new QLabel(&dialog);
    status->setWordWrap(true);
    status->setStyleSheet(fxm_themed(QStringLiteral("color:@mixed;")));
    status->hide();
    layout->addWidget(status);
    auto *buttons = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [&]() {
        QString error;
        if (chart_data_from_text(layer, editor->toPlainText(), &error)) {
            dialog.accept();
            return;
        }
        status->setText(error);
        status->show();
    });
    return dialog.exec() == QDialog::Accepted;
}

} // namespace fxm::ui
