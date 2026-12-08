#include "ui/flux-branding.h"
#include "flux-locale.h"
#include "flux-theme-tokens.h"

#include <QApplication>
#include <QCoreApplication>
#include <QFile>
#include <QFontDatabase>
#include <QPainter>
#include <QSvgRenderer>

#include <algorithm>

namespace flux::ui {
namespace {

} // namespace

void applyFluxBrandFont(QApplication &application)
{
    static const QString family = [] {
        const QStringList files = {
            QStringLiteral("Satoshi-Regular.otf"),
            QStringLiteral("Satoshi-Italic.otf"),
            QStringLiteral("Satoshi-Medium.otf"),
            QStringLiteral("Satoshi-MediumItalic.otf"),
            QStringLiteral("Satoshi-Bold.otf"),
            QStringLiteral("Satoshi-BoldItalic.otf"),
            QStringLiteral("Satoshi-Black.otf"),
            QStringLiteral("Satoshi-BlackItalic.otf"),
        };
        QString result;
        for (const QString &file : files) {
            const int id = QFontDatabase::addApplicationFont(
                QStringLiteral(":/fonts/fonts/") + file);
            const QStringList families = QFontDatabase::applicationFontFamilies(id);
            if (result.isEmpty() && !families.isEmpty())
                result = families.constFirst();
        }
        return result;
    }();

    QFont font = application.font();
    if (!family.isEmpty())
        font.setFamily(family);
    font.setStyleStrategy(QFont::PreferAntialias);
    application.setFont(font);
}

QIcon fluxEncoderIcon()
{
    QFile file(QStringLiteral(":/branding/flux-encoder-icon.svg"));
    if (!file.open(QIODevice::ReadOnly))
        return {};
    QSvgRenderer renderer(file.readAll());
    if (!renderer.isValid())
        return QIcon(QStringLiteral(":/branding/flux-encoder-icon.svg"));

    QIcon icon;
    const int sizes[] = {16, 20, 24, 32, 48, 64, 96, 128, 256};
    for (const int size : sizes) {
        QPixmap pixmap(size, size);
        pixmap.fill(Qt::transparent);
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
        renderer.render(&painter, pixmap.rect());
        icon.addPixmap(pixmap);
    }
    return icon;
}

flux::brand::CardSpec fluxEncoderCardSpec()
{
    flux::brand::CardSpec spec;
    spec.product = QStringLiteral("Flux Encoder");
    spec.tagline = QStringLiteral("Fast, reliable media encoding");
    spec.version = QCoreApplication::applicationVersion();
    const QString dev = QCoreApplication::instance()->property("fluxDevelopmentVersion").toString();
    if (!dev.isEmpty()) spec.build = QStringLiteral("Development Version ") + dev;
    spec.copyright = QStringLiteral("© 2026 OMNIATV. All rights reserved.");
    spec.aboutTitle = flux_text("FluxEncoder.AboutTitle");
    spec.iconPath = QStringLiteral(":/branding/flux-encoder-icon.svg");
    spec.accent = flux::theme::workspace_color("@accent_bright", flux::theme::kEncoderAccent);
    return spec;
}

void showFluxEncoderAbout(QWidget *parent)
{
    flux::brand::showAbout(parent, fluxEncoderCardSpec(), fluxEncoderIcon());
}

} // namespace flux::ui
