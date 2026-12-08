#pragma once

#include <QIcon>
#include <QPixmap>
#include "flux-brand-card.h"

class QApplication;
class QWidget;

namespace flux::ui {

void applyFluxBrandFont(QApplication &application);
QIcon fluxEncoderIcon();
flux::brand::CardSpec fluxEncoderCardSpec();
void showFluxEncoderAbout(QWidget *parent);

class FluxEncoderSplash final : public flux::brand::SplashScreen {
public:
    FluxEncoderSplash() : flux::brand::SplashScreen(fluxEncoderCardSpec())
    {
        setPumpEvents(true);
    }
};

} // namespace flux::ui
