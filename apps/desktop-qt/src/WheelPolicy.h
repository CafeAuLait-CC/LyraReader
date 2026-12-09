#pragma once
#include "lyra_reader_desktop.h"
#include <QObject>

// Stateless QML access to the shared wheel policy.
//
// The Qt view used to scale `angleDelta` by 25 × lines / 120 locally. That arithmetic now lives
// in the Rust session policy and its desktop adapter; this type is only the QML-callable seam.
// It holds no document or reader state, allocates nothing and is safe to call per wheel event:
// the boundary performs one f64 subtraction and multiply per axis.
class WheelPolicy : public QObject {
    Q_OBJECT
    Q_PROPERTY(double pointsPerLine READ pointsPerLine CONSTANT)
public:
    explicit WheelPolicy(QObject *parent=nullptr);

    // One line-based wheel detent, in screen points (25 for the shipping policy).
    double pointsPerLine() const;

    // One Qt wheel axis -> the shared top-origin scroll offset delta.
    //
    // The caller passes `QQuickWheelEvent.pixelDelta`/`angleDelta` for the same axis, whether
    // the device is precise, and `Qt.styleHints.wheelScrollLines`. Consumers add the result to
    // their content offset; it already carries the policy's sign.
    Q_INVOKABLE double scrollDelta(double pixelDelta,double angleDelta,bool precise,double wheelScrollLines) const;
};
