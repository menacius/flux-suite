#pragma once

/* The encoding profiles for QML: the built-in ones (read only) and the
 * user's own, kept in encoding-profiles.json in the data folder, for every
 * profile and scene collection alike. */

#include "engine/media/encoding-profiles.h"

#include <QObject>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <vector>

class QQmlEngine;
class QJSEngine;

class EncodingProfiles : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    /* The built-in ones, then the user's: [{id, name, builtin, recording,
     * platform, width, height, codec, color, rateControl, bitrate,
     * highBitrate, cq, preset, keyframeSeconds, audioBitrate, summary}]. */
    Q_PROPERTY(QVariantList profiles READ profiles NOTIFY changed)

public:
    static EncodingProfiles *instance();
    static EncodingProfiles *create(QQmlEngine *, QJSEngine *);

    QVariantList profiles() const;
    /* The same, in the same order. */
    std::vector<flux::broadcaster::media::EncodingProfile> all() const;
    bool find(const QString &id, flux::broadcaster::media::EncodingProfile &profile) const;
    QString displayName(const flux::broadcaster::media::EncodingProfile &profile) const;
    /* With `fps`, the bitrate at that rate; else both. */
    static QString summary(const flux::broadcaster::media::EncodingProfile &profile, int fps = 0);

    /* A new profile of the user's, a copy of `from` (the defaults when "").
     * Returns its id. */
    Q_INVOKABLE QString add(const QString &name, const QString &from = {}, bool recording = false);
    /* Adds one with these settings (an output's). */
    QString addProfile(flux::broadcaster::media::EncodingProfile profile);
    /* Keys as in `profiles`; "size" as "WxH" or "". Built-in ones stay. */
    Q_INVOKABLE void set(const QString &id, const QString &key, const QVariant &value);
    Q_INVOKABLE void remove(const QString &id);

signals:
    void changed();

private:
    EncodingProfiles();
    QString path() const;
    void load();
    void save() const;
    QString freeName(const QString &wanted) const;

    std::vector<flux::broadcaster::media::EncodingProfile> m_own;
};
