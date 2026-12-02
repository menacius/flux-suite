#pragma once

#include <QChar>
#include <QLocale>
#include <QString>

/* Greek all-caps orthography: capital letters carry no tonos. Qt's
 * QFont::AllUppercase / QString::toUpper() keep it (ά -> Ά), so the accent is
 * removed from the source letters first. Every mapping is one UTF-16 unit to
 * one UTF-16 unit (and one 2-byte UTF-8 sequence to another), so offsets,
 * ranges and cluster maps computed on the original text stay valid.
 * The diaeresis is part of the letter and is kept: ΐ/ΰ become ϊ/ϋ and uppercase
 * to Ϊ/Ϋ. */
namespace fxm::text {

inline QChar greek_caps_base_letter(QChar ch)
{
    switch (ch.unicode()) {
    case 0x03AC: return QChar(0x03B1); /* ά -> α */
    case 0x03AD: return QChar(0x03B5); /* έ -> ε */
    case 0x03AE: return QChar(0x03B7); /* ή -> η */
    case 0x03AF: return QChar(0x03B9); /* ί -> ι */
    case 0x03CC: return QChar(0x03BF); /* ό -> ο */
    case 0x03CD: return QChar(0x03C5); /* ύ -> υ */
    case 0x03CE: return QChar(0x03C9); /* ώ -> ω */
    case 0x0390: return QChar(0x03CA); /* ΐ -> ϊ */
    case 0x03B0: return QChar(0x03CB); /* ΰ -> ϋ */
    case 0x0386: return QChar(0x0391); /* Ά -> Α */
    case 0x0388: return QChar(0x0395); /* Έ -> Ε */
    case 0x0389: return QChar(0x0397); /* Ή -> Η */
    case 0x038A: return QChar(0x0399); /* Ί -> Ι */
    case 0x038C: return QChar(0x039F); /* Ό -> Ο */
    case 0x038E: return QChar(0x03A5); /* Ύ -> Υ */
    case 0x038F: return QChar(0x03A9); /* Ώ -> Ω */
    default: return ch;
    }
}

/* Replaces accented Greek letters in [start, start + length) in place. */
inline void greek_caps_strip_accents(QString &text, int start, int length)
{
    const int end = qMin(text.size(), start + length);
    for (int i = qMax(0, start); i < end; ++i) {
        const QChar base = greek_caps_base_letter(text.at(i));
        if (base != text.at(i))
            text[i] = base;
    }
}

/* Whole-string upper-casing for callers that transform text themselves. */
inline QString greek_caps_upper(const QString &text, const QLocale &locale)
{
    QString source = text;
    greek_caps_strip_accents(source, 0, source.size());
    return locale.toUpper(source);
}

} // namespace fxm::text
