#pragma once
#include <QImage>
#include <QString>
#include <QList>
struct ResidentImage;

// GUI-thread LRU shared by tabs and windows. Visible items can retain a shared image after eviction.
namespace RasterCache {
QImage get(const QString &key);
bool contains(const QString &key);
struct CachedRaster {
    QImage image;
    int thumbnailPage = -1;
    double scale = 0; // Zero is a preview, never a ready thumbnail.
};
void put(const QString &key,const QImage &image,int thumbnailPage=-1,double scale=0);
void remove(const QString &key);
QList<CachedRaster> clearPrefix(const QString &prefix,bool collectThumbnails=false);
int costKiB();
constexpr int minimumBudgetMiB=16,maximumBudgetMiB=1024,budgetStepMiB=16;
int budgetMiB();
bool validBudgetMiB(int value);
bool setBudgetMiB(int value);
constexpr int maximumKiB=96*1024;
// Reductions of completed main-canvas rasters, retained across working-set eviction.
// Unlike the general CPU LRU, these entries retain their source-payload budget lease.
QImage backdrop(const QString &key);
bool hasBackdrop(const QString &key);
void putBackdrop(const QString &key,const ResidentImage &image);
int backdropCostKiB();
constexpr int maximumBackdropKiB=8*1024;
}
