#include "ApplicationIcon.h"
#include <QGuiApplication>
#include <QIcon>
#include <QImage>
#include <QWindow>
#include <cstdio>

int main(int argc, char **argv) {
    QGuiApplication app(argc, argv);
    installApplicationIcon();
    const auto icon = QGuiApplication::windowIcon();
    if (icon.isNull()) return 1;
    for (const int size : {16, 32, 64, 128, 256, 512, 1024}) {
        const QImage original(QStringLiteral(":/application-icons/%1.png").arg(size));
        if (original.size() != QSize(size, size) || !icon.availableSizes().contains(original.size()))
            return 2;
        const auto actual = icon.pixmap(original.size()).toImage().convertToFormat(QImage::Format_ARGB32_Premultiplied);
        if (actual != original.convertToFormat(QImage::Format_ARGB32_Premultiplied)) return 3;
    }
    QWindow window;
    if (window.icon().isNull()) return 4;
    std::puts("PASS: seven original macOS PNG sizes and native application/window icon");
    return 0;
}
