#pragma once
#include <QQuickItem>
#include <QQuickWindow>
#include <QMouseEvent>
#include <QCursor>

// Input ownership only: no page geometry or text-selection rules live here.
// Page controls hand an already accepted text press to this retained canvas item.
class SelectionGrabber : public QQuickItem {
    Q_OBJECT
    Q_PROPERTY(bool pressed READ pressed NOTIFY pressedChanged)
public:
    explicit SelectionGrabber(QQuickItem *parent=nullptr):QQuickItem(parent) {
        setAcceptedMouseButtons(Qt::LeftButton);setKeepMouseGrab(true);

    }
    bool pressed() const {return m_pressed;}
    Q_INVOKABLE bool capture(QQuickItem *source,const QPointF &) {
        if(!source || !window() || source->window()!=window() || m_pressed)return false;
        m_pressed=true;grabMouse();
        if(window()->mouseGrabberItem()!=this){m_pressed=false;return false;}
        setCursor(QCursor(Qt::IBeamCursor));forceActiveFocus(Qt::MouseFocusReason);emit pressedChanged();return true;
    }
    Q_INVOKABLE void releasePointer() {
        if(!m_pressed)return;
        m_pressed=false;unsetCursor();ungrabMouse();emit pressedChanged();
    }
signals:
    void pressedChanged();
    void pointerMoved(const QPointF &position);
    void pointerReleased(const QPointF &position);
    void pointerCancelled();
protected:
    void mousePressEvent(QMouseEvent *event) override {event->ignore();}
    void mouseMoveEvent(QMouseEvent *event) override {
        event->accept();if(m_pressed)emit pointerMoved(event->position());
    }
    void mouseReleaseEvent(QMouseEvent *event) override {
        if(event->button()!=Qt::LeftButton){event->ignore();return;}
        event->accept();m_pressed=false;unsetCursor();emit pressedChanged();emit pointerReleased(event->position());
    }
    void mouseUngrabEvent() override {
        if(!m_pressed)return;
        m_pressed=false;unsetCursor();emit pressedChanged();emit pointerCancelled();
    }
private:
    bool m_pressed=false;
};
