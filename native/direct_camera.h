#pragma once
#include "direct_motion.h"
#include "dzbasiccamera.h"
#include "dzundostack.h"
#include "dzviewportmgr.h"
#include <QApplication>
#include <QMouseEvent>
#include <QPointer>
#include <QtMath>
#include <memory>

namespace direct {

// Keep the DAZ focal point as the pivot. Framing a face or panning to a hand
// must survive the next orbit without recentering the figure on its hip.
class CameraNavigation {
    static constexpr qreal dragThreshold=5.; // viewport logical pixels
    QPointer<Dz3DViewport> view;
    QPointer<DzCamera> camera;
    QPointer<QObject> receiver;
    std::unique_ptr<QMouseEvent> press;
    Qt::MouseButton button = Qt::NoButton;
    QPointF last;
    QVector3D pivot, across, down, horizontal;
    QQuaternion origin;
    StartValues originalChannels;
    double originalDistance = 0;
    float startPitch = 0, pitch = 0, yaw = 0, speed = 1;
    bool moved = false, zoomed = false;

    static bool movable(DzCamera *c) {
        return canMove(c) && c->getFocalDistance()>0 && std::isfinite(c->getFocalDistance())
            && !(c->getPointAtTarget() && c->getPointAtStrength()>0);
    }
    static bool orbitable(DzCamera *c) {
        // The six fixed DAZ views must keep their prescribed orientations.
        return c->getType()>=DzCamera::PerspectiveCamera && canTurn(c);
    }
    static DzFloatProperty *focusControl(DzCamera *c) {
        auto basic=qobject_cast<DzBasicCamera*>(c);
        return basic ? basic->getFocalDistanceControl() : nullptr;
    }
    static void place(DzCamera *c,QVector3D center) {
        const QVector3D offset(0,0,float(c->getFocalDistance()));
        moveTo(c,center+worldRotation(c).rotatedVector(offset));
    }
    void capture() {
        if (moved) return;
        moved=true;
        originalChannels.clear();
        originalChannels.remember(camera,true);
        view->grabMouse(button==Qt::LeftButton ? Qt::ClosedHandCursor : Qt::SizeAllCursor);
    }
public:
    bool active() const { return button!=Qt::NoButton; }
    bool matches(Dz3DViewport *v) const {
        return view && v==view && camera && v->getCamera()==camera;
    }
    bool held(Qt::MouseButtons buttons) const { return buttons.testFlag(button); }
    bool released(Qt::MouseButton b) const { return b==button; }

    bool begin(Dz3DViewport *v,DzViewportMgr *mgr,QObject *target,QMouseEvent *e,QPointF local) {
        auto *c=v->getCamera();
        if (!movable(c) || !mgr || v->isNavigating()) return false;
        // DAZ draws its own draggable navigation buttons inside the viewport,
        // without child widgets. Leave the camera cube and button strip to it.
        if (v->getToolBarMode()==Dz3DViewport::CameraCubeHUD) {
            const qreal inset=v->width()-local.x();
            if ((inset<36 && local.y()<172) || QLineF(local,{v->width()-80.,88.}).length()<42.)
                return false;
        }
        pivot=position(c->getFocalPoint());
        originalDistance=c->getFocalDistance();
        speed=mgr->getMouseDragScalar();
        if (e->button()==Qt::LeftButton) {
            if (!orbitable(c)) return false;
            origin=worldRotation(c);
            const auto forward=origin.rotatedVector({0,0,-1});
            horizontal=QVector3D::crossProduct(forward,{0,1,0}).normalized();
            if (horizontal.isNull()) horizontal=origin.rotatedVector({1,0,0});
            startPitch=pitch=qRadiansToDegrees(std::asin(std::clamp(forward.y(),-1.f,1.f)));
            yaw=0;
        } else {
            Projection plane;
            if (!plane.read(v) || !plane.panBasis(pivot,across,down)) return false;
        }
        view=v;
        camera=c;
        receiver=target;
        // DzPickTool selects and opens its menu on press. Deliver that same
        // press just before the native release if this turns out to be a click.
        press.reset(e->clone());
        last=local;
        button=e->button();
        moved=zoomed=false;
        return true;
    }

    void move(QPointF local) {
        const auto delta=local-last;
        if (delta.isNull() || (!moved && QLineF(local,last).length()<dragThreshold)) return;
        capture();
        last=local;
        // A short lock per camera update keeps both undo and redo intact,
        // including when the active camera is a node in the scene.
        DzUndoStackLock lock;
        if (button==Qt::LeftButton) {
            const auto gain=.3f*speed;
            yaw-=float(delta.x())*gain;
            const float limit=std::max(89.5f,std::abs(startPitch));
            pitch=std::clamp(pitch-float(delta.y())*gain,-limit,limit);
            const auto turn=QQuaternion::fromAxisAndAngle({0,1,0},yaw)
                           *QQuaternion::fromAxisAndAngle(horizontal,pitch-startPitch);
            turnTo(camera,(turn*origin).normalized());
        } else {
            // Grab the scene at its focal depth, even after a wheel event.
            const float scale=speed*float(camera->getFocalDistance()/originalDistance);
            pivot-=(across*float(delta.x())+down*float(delta.y()))*scale;
        }
        place(camera,pivot);
        lock.unlock();
        view->updateView();
    }

    void wheel(Dz3DViewport *v,DzViewportMgr *mgr,const QWheelEvent *e) {
        auto *c=v->getCamera();
        auto *focus=focusControl(c);
        if (!mgr || !movable(c) || !editable(focus) || focus->getOwner()!=c) return;
        const double ticks=e->angleDelta().y() ? e->angleDelta().y()/120. : e->pixelDelta().y()/100.;
        if (!ticks) return;
        if (active()) { capture(); zoomed=true; }
        const auto center=position(c->getFocalPoint());
        const double distance=c->getFocalDistance();
        const double factor=mgr->getMouseWheelScalar()*(mgr->getInvertMouseWheel() ? -.08 : .08);
        const double nearLimit=std::min(distance,std::max(.1,c->getNearClippingPlane()*1.05));
        const double farLimit=std::max(distance,c->getFarClippingPlane()*.99);
        const double next=std::clamp(distance*std::exp(ticks*factor),nearLimit,farLimit);
        DzUndoStackLock lock;
        c->setFocalDistance(next);
        place(c,center);
        lock.unlock();
        v->updateView();
    }

    void stop(bool cancel=false) {
        if (!active()) return;
        button=Qt::NoButton;
        if (moved && cancel && matches(view)) {
            DzUndoStackLock lock;
            originalChannels.restore();
            if (zoomed && editable(focusControl(camera))) camera->setFocalDistance(originalDistance);
            lock.unlock();
            view->updateView();
        }
        if (moved && view && QWidget::mouseGrabber()==view) view->releaseMouse();
        press.reset();
        receiver=nullptr;
        camera=nullptr;
        view=nullptr;
    }
    bool finish() {
        const auto target=receiver;
        auto event=std::move(press);
        const bool consume=moved || !target;
        stop();
        if (!consume) QApplication::sendEvent(target,event.get());
        return consume;
    }
};
} // namespace direct
