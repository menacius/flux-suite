/* Shared by the editor preview (text-layout-rendering.inc) and the
 * runtime renderer (scene-masks-properties.inc).
 * Included inside both translation units; keep it free of includes. */

static QLocale locale_for_text_transform(const QString &text)
{
    QLocale locale;
    for (const QChar ch : text) {
        uint u = ch.unicode();
        if (u >= 0x0370 && u <= 0x03FF)
            return QLocale(QLocale::Greek, QLocale::Greece);
        if (QStringLiteral("ıİşŞğĞçÇ").contains(ch))
            return QLocale(QLocale::Turkish, QLocale::Turkey);
        if (ch == QChar(0x00DF))
            return QLocale(QLocale::German, QLocale::Germany);
    }
    return locale;
}


static QString php_date_format(const QString &format, const QDateTime &date_time,
                               const QLocale &locale = QLocale::c())
{
    QString out;
    const QDate date = date_time.date();
    const QTime time = date_time.time();
    /* With a day number the month takes its in-date form ("9 Δεκεμβρίου"),
     * on its own the standalone one ("Δεκέμβριος"). */
    bool with_day = false;
    for (int i = 0; i < format.size(); ++i) {
        if (format.at(i) == QLatin1Char('\\')) { ++i; continue; }
        if (format.at(i) == QLatin1Char('d') || format.at(i) == QLatin1Char('j'))
            with_day = true;
    }
    auto month_name = [&](QLocale::FormatType type) {
        return with_day ? locale.monthName(date.month(), type)
                        : locale.standaloneMonthName(date.month(), type);
    };
    const QString am = locale.language() == QLocale::C ? QStringLiteral("AM")
                                                       : locale.amText();
    const QString pm = locale.language() == QLocale::C ? QStringLiteral("PM")
                                                       : locale.pmText();
    for (int i = 0; i < format.size(); ++i) {
        const QChar token = format.at(i);
        if (token == QLatin1Char('\\') && i + 1 < format.size()) {
            out.append(format.at(++i));
            continue;
        }
        switch (token.unicode()) {
        case 'd': out += QString("%1").arg(date.day(), 2, 10, QChar('0')); break;
        case 'D': out += locale.dayName(date.dayOfWeek(), QLocale::ShortFormat); break;
        case 'j': out += QString::number(date.day()); break;
        case 'l': out += locale.dayName(date.dayOfWeek(), QLocale::LongFormat); break;
        case 'F': out += month_name(QLocale::LongFormat); break;
        case 'm': out += QString("%1").arg(date.month(), 2, 10, QChar('0')); break;
        case 'M': out += month_name(QLocale::ShortFormat); break;
        case 'n': out += QString::number(date.month()); break;
        case 'Y': out += QString::number(date.year()); break;
        case 'y': out += QString("%1").arg(date.year() % 100, 2, 10, QChar('0')); break;
        case 'a': out += (time.hour() < 12 ? am : pm).toLower(); break;
        case 'A': out += (time.hour() < 12 ? am : pm).toUpper(); break;
        case 'g': { int h = time.hour() % 12; out += QString::number(h == 0 ? 12 : h); break; }
        case 'G': out += QString::number(time.hour()); break;
        case 'h': { int h = time.hour() % 12; out += QString("%1").arg(h == 0 ? 12 : h, 2, 10, QChar('0')); break; }
        case 'H': out += QString("%1").arg(time.hour(), 2, 10, QChar('0')); break;
        case 'i': out += QString("%1").arg(time.minute(), 2, 10, QChar('0')); break;
        case 's': out += QString("%1").arg(time.second(), 2, 10, QChar('0')); break;
        case 'U': out += QString::number(date_time.toSecsSinceEpoch()); break;
        default: out.append(token); break;
        }
    }
    return out;
}

/* Set while the title source lays a clock out at other times to build its
 * glyphs ahead (prebuild_clock_glyph_walls): the clock shows this time. */
static thread_local const QDateTime *t_clock_time_override = nullptr;

static QString clock_text_for_layer(const Layer &layer)
{
    QString format = QString::fromStdString(layer.clock_format);
    if (format.isEmpty()) format = QStringLiteral("H:i:s");
    const QLocale locale = layer.clock_locale.empty()
        ? QLocale::system()
        : QLocale(QString::fromStdString(layer.clock_locale));
    return php_date_format(format,
                           t_clock_time_override ? *t_clock_time_override
                                                 : QDateTime::currentDateTime(),
                           locale);
}

static QString display_text_for_style(const Layer &layer)
{
    QString text = layer.type == LayerType::Clock
        ? clock_text_for_layer(layer)
        : QString::fromStdString(effective_external_string(
              layer, ExternalPropertyPaths::TextContent, layer.text_content));
    if (layer.text_style == 1)
        return fxm::text::greek_caps_upper(text, locale_for_text_transform(text));
    return text;
}

static void apply_text_style_to_font(QFont &font, const Layer &layer)
{
    if (layer.text_style == 2)
        font.setCapitalization(QFont::SmallCaps);
    if (layer.text_style == 3 || layer.text_style == 4)
        font.setPixelSize(std::max(1, (int)std::round(font.pixelSize() * 0.65)));
}

static QFont font_for_layer(const Layer &layer, double t)
{
    const QString family = QString::fromStdString(layer.font_family);
    const QString style = QString::fromStdString(layer.font_style);
    QFontDatabase fdb;
    QFont font = !style.isEmpty()
        ? fdb.font(family, style, (int)std::round(eval_text_font_size(layer, t)))
        : QFont(family);
    font.setFamily(family);
    font.setPixelSize((int)std::round(eval_text_font_size(layer, t)));
    if (!style.isEmpty())
        font.setStyleName(style);
    font.setBold(layer.font_bold);
    font.setItalic(layer.font_italic);
    font.setUnderline(layer.text_underline);
    font.setStrikeOut(layer.text_strikethrough);
    font.setKerning(layer.kerning_mode != 2 && layer.font_kerning);
    const float effective_tracking = (float)eval_char_tracking(layer, t) + (layer.kerning_mode == 2 ? layer.manual_kerning : 0.0f);
    font.setLetterSpacing(QFont::AbsoluteSpacing, effective_tracking);
    font.setWordSpacing(!layer.rich_text.empty()
                            ? layer.rich_text.default_format.word_spacing
                            : layer.text_word_spacing);
    font.setStretch(std::clamp((int)std::round(eval_char_scale_x(layer, t) * 100.0), 1, 4000));
    apply_text_style_to_font(font, layer);
    return font;
}
