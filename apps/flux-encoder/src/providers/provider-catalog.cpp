#include "providers/provider-catalog.h"
#include "flux-locale.h"
#include "flux-encoder-provider-version.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QStandardPaths>
namespace flux {
QString sharedRenderer(const QString &providerId){
    // One renderer for the whole suite: the one installed with the program
    // itself (sibling folder of the Encoder), so the editor, the OBS plugin and
    // the Encoder always composite with the same code.
    QString program;
    if(providerId==QStringLiteral("org.fluxmotion.renderer"))program=QStringLiteral("../Flux Motion/flux-motion-renderer");
    else if(providerId==QStringLiteral("org.fluxvision.renderer"))program=QStringLiteral("../Flux Vision/flux-vision-renderer");
    else return {};
    const QDir appDir(QCoreApplication::applicationDirPath());
    for(const QString &name:{program+QStringLiteral(".exe"),program}){
        const QFileInfo info(appDir.absoluteFilePath(name));
        if(info.isFile()&&info.isExecutable())return info.canonicalFilePath();
    }
    return {};
}
ProviderCatalog::ProviderCatalog(QObject *parent):QObject(parent){}
void ProviderCatalog::discover(){providers_.clear();QStringList roots={QCoreApplication::applicationDirPath()+QStringLiteral("/providers"),QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)+QStringLiteral("/providers")};for(const QString &root:roots){QDir dir(root);for(const QString &folder:dir.entryList(QDir::Dirs|QDir::NoDotAndDotDot)){const QString path=dir.filePath(folder+QStringLiteral("/provider.json"));QFile f(path);if(!f.open(QIODevice::ReadOnly))continue;QJsonParseError e;const auto doc=QJsonDocument::fromJson(f.readAll(),&e);if(e.error!=QJsonParseError::NoError||!doc.isObject())continue;const auto j=doc.object();ProviderManifest p;p.id=j.value("id").toString();p.name=j.value("name").toString();p.version=j.value("version").toString();p.vendor=j.value("vendor").toString();p.abiVersion=j.value("fluxEncoderProviderAbi").toInt();p.protocolVersion=j.value("protocolVersion").toInt(1);p.executionMode=j.value("executionMode").toString("out-of-process");
#ifdef Q_OS_WIN
p.executable=j.value("executable").toString();
#else
p.executable=j.value("linuxExecutable").toString(j.value("executable").toString());
#endif
p.executablePath=QFileInfo(dir.filePath(folder+QLatin1Char('/')+p.executable)).absoluteFilePath();if(const QString shared=sharedRenderer(p.id);!shared.isEmpty())p.executablePath=shared;p.manifestPath=path;for(const auto &v:j.value("projectExtensions").toArray())p.projectExtensions<<v.toString();if(p.abiVersion!=int(FLUX_ENCODER_RENDER_PROVIDER_ABI_VERSION))p.unavailableReason=flux_text("FluxEncoder.ProviderABIIsIncompatibleWithHostABI").arg(p.abiVersion).arg(FLUX_ENCODER_RENDER_PROVIDER_ABI_VERSION);else if(p.executionMode!=QStringLiteral("out-of-process"))p.unavailableReason=flux_text("FluxEncoder.OnlyOutOfProcessProvidersAreAccepted");else if(p.executable.isEmpty()||!QFileInfo(p.executablePath).isExecutable())p.unavailableReason=flux_text("FluxEncoder.ProviderExecutableIsNotInstalled");else p.usable=true;if(!p.id.isEmpty())providers_<<p;}}}
bool ProviderCatalog::hasUsableProvider() const{for(const auto &p:providers_)if(p.usable)return true;return false;}
const ProviderManifest *ProviderCatalog::providerForPath(const QString &path) const{const QString suffix=QStringLiteral("*.%1").arg(QFileInfo(path).suffix().toLower());for(const auto &p:providers_)if(p.usable)for(const QString &pattern:p.projectExtensions)if(pattern.toLower()==suffix)return &p;return nullptr;}
const ProviderManifest *ProviderCatalog::providerById(const QString &id) const{for(const auto &p:providers_)if(p.id==id)return &p;return nullptr;}
}
