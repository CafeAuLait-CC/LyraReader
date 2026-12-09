#include "WheelPolicy.h"

WheelPolicy::WheelPolicy(QObject *parent) : QObject(parent) {}

double WheelPolicy::pointsPerLine() const {
    return lyra_reader_desktop_wheel_points_per_line();
}

double WheelPolicy::scrollDelta(double pixelDelta,double angleDelta,bool precise,double wheelScrollLines) const {
    // Pure scalar bridge: no allocation, lock, document or I/O work on the input path.
    return lyra_reader_desktop_wheel_scroll_delta(pixelDelta,angleDelta,precise,wheelScrollLines);
}
