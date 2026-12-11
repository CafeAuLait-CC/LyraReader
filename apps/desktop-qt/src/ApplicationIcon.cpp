#include "ApplicationIcon.h"
#include <QGuiApplication>
#include <QIcon>

void installApplicationIcon() {
    QIcon icon;
    for (const int size : {16, 32, 64, 128, 256, 512, 1024})
        icon.addFile(QStringLiteral(":/application-icons/%1.png").arg(size));
    QGuiApplication::setWindowIcon(icon);
}
