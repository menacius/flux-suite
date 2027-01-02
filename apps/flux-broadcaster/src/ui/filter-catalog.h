#pragma once

/* What the video and audio filters are called and take: { kind, label, params
 * [{ key, label, type, min, max, step, value, unit, ... }], group }, for the
 * windows that edit them. Shared with Flux Vision, whose effects they are too.
 *
 * Its texts are translated in the context they always had (EngineController). */

#include <QCoreApplication>
#include <QStringList>
#include <QVariantList>

class FilterCatalog {
    Q_DECLARE_TR_FUNCTIONS(EngineController)

public:
    /* type: "audio", or the video ones. maskNames, maskIds: what "Mask from a
     * source" can look through. */
    static QVariantList kinds(const QString &type, const QStringList &maskNames = {}, const QVariantList &maskIds = {});

private:
    static QVariantList blurParams();
    static QVariantList sdfEffectParams();
    static QVariantList shapeMaskParams();
    static QVariantList colorGradeParams();
    static QVariantList transformParams();
    static QVariantList sharpenParams();
    static QVariantList styleParams(const QString &kind);
    static QVariantList dynamicMaskParams(const QStringList &maskNames, const QVariantList &maskIds);
    static QVariantList customShaderParams();
    static QVariantList nvidiaFilterKinds();
    static QVariantList nvidiaVideoFilterKinds();
};

QVariantMap filter_param(const QString &key, const QString &label, const QString &type, double min, double max,
                         double step, double value, const QString &unit = {});
