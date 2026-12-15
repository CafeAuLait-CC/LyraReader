#pragma once
#include <QObject>
#include <QQuickWindow>
#include <QScopedPointer>

// Native input, frames and window lifetime remain on QQuickWindow. Reading-state
// assertions use the same public surface protocol as the production workspace.
QObject *readerSurfaceForTest(QObject *object);
template<class T,class Cleanup>
QObject *readerSurfaceForTest(const QScopedPointer<T,Cleanup> &object) {
    return readerSurfaceForTest(object.data());
}
