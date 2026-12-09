import QtQuick
import QtQuick.Controls

// SpinBox stores integers. Keep the annotation's fractional points at this UI boundary;
// changing the selected object never writes the rounded display value back to its record.
SpinBox {
    id: control
    property real minimum: 0
    property real maximum: 0
    property real sourceValue: 0
    readonly property int pointScale: 1000
    signal pointsModified(real points)
    from: Math.round(minimum * pointScale)
    to: Math.round(maximum * pointScale)
    stepSize: pointScale
    value: Math.round(sourceValue * pointScale)
    editable: true
    validator: DoubleValidator {
        bottom: control.minimum; top: control.maximum
        decimals: 3; notation: DoubleValidator.StandardNotation
        locale: control.locale.name
    }
    textFromValue: function(value, locale) { return (value / pointScale).toLocaleString(locale, "g", 6); }
    valueFromText: function(text, locale) { return Math.round(Number.fromLocaleString(locale, text) * pointScale); }
    onValueModified: pointsModified(value / pointScale)
}
