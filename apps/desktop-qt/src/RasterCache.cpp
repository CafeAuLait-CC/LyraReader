#include "RasterCache.h"
#include <QCache>
#include "RenderBudget.h"
#include <cmath>

namespace {
QCache<QString,RasterCache::CachedRaster> &images() {static QCache<QString,RasterCache::CachedRaster> cache(RasterCache::maximumKiB);return cache;}
QCache<QString,ResidentImage> &backdrops() {static QCache<QString,ResidentImage> cache(RasterCache::maximumBackdropKiB);return cache;}
}
QImage RasterCache::get(const QString &key) {auto *image=images().object(key);return image ? image->image : QImage{};}
bool RasterCache::contains(const QString &key) {return images().contains(key);}
void RasterCache::put(const QString &key,const QImage &image,int thumbnailPage,double scale) {
    images().insert(key,new CachedRaster{image,thumbnailPage,scale},int((image.sizeInBytes()+1023)/1024));
}
void RasterCache::remove(const QString &key) { images().remove(key); }
QList<RasterCache::CachedRaster> RasterCache::clearPrefix(const QString &prefix,bool collectThumbnails) {
    // Detach all old keys before re-insertion: a permutation can contain cycles.
    QList<CachedRaster> retained;
    for(const auto &key:images().keys()) {
        if(!key.startsWith(prefix))continue;
        if(collectThumbnails) {
            const auto *entry=images().object(key);
            if(entry && entry->thumbnailPage>=0)retained.append(*entry);
        }
        images().remove(key);
    }
    for(const auto &key:backdrops().keys())if(key.startsWith(prefix))backdrops().remove(key);
    return retained;
}
int RasterCache::costKiB() {return images().totalCost();}
int RasterCache::budgetMiB() {return images().maxCost()/1024;}
bool RasterCache::validBudgetMiB(int value) {return value>=minimumBudgetMiB && value<=maximumBudgetMiB && value%budgetStepMiB==0;}
bool RasterCache::setBudgetMiB(int value) {
    if(!validBudgetMiB(value))return false;
    images().setMaxCost(value*1024);return true;
}
QImage RasterCache::backdrop(const QString &key) {auto *image=backdrops().object(key);return image ? image->pixels : QImage{};}
bool RasterCache::hasBackdrop(const QString &key) {return backdrops().contains(key);}
void RasterCache::putBackdrop(const QString &key,const ResidentImage &image) {
    if(image.isNull() || !image.allocation || image.pixels.sizeInBytes()>qint64(maximumBackdropKiB)*1024)return;
    backdrops().insert(key,new ResidentImage(image),int((image.pixels.sizeInBytes()+1023)/1024));
}
int RasterCache::backdropCostKiB() {return backdrops().totalCost();}
