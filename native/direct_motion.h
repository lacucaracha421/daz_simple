#pragma once
#include "direct_rig.h"
#include "direct_projection.h"
#include "direct_solver.h"
#include <QtMath>
#include <array>
#include <cmath>
#include <vector>

namespace direct {

inline QQuaternion fromDaz(const DzQuat &q) {
    return QQuaternion(q.getW(),-q.getX(),-q.getY(),-q.getZ()).normalized();
}
inline QQuaternion worldRotation(DzNode *n) { return fromDaz(n->getWSRot()); }

inline bool editable(DzFloatProperty *p) {
    return p && !p->isAlias() && !p->isLocked()
        && (!p->isClamped() || p->getMin()<p->getMax());
}
inline bool writeAngle(DzFloatProperty *p,double value) {
    if (!editable(p)) return p && std::abs(p->getValue()-value)<.001;
    const double next=p->isClamped()?std::clamp(value,p->getMin(),p->getMax()):value;
    if (std::abs(next-p->getValue())>1.e-6) p->setValue(next);
    return std::abs(p->getValue()-value)<.001;
}
inline std::array<DzFloatProperty*,3> rotations(DzNode *n) {
    return {n->getXRotControl(),n->getYRotControl(),n->getZRotControl()};
}
// setValue takes a keyed value. The visible angle can include a separate
// controller (for example, the neutral eye divergence on a character).
inline bool poseAngle(DzFloatProperty *p,double degrees) {
    if (!editable(p) || !std::isfinite(degrees)) return false;
    const auto goal=p->isClamped()?std::clamp(degrees,p->getMin(),p->getMax()):degrees;
    double key=p->hasControllers()?p->adjustValue(float(goal)):goal;
    if (!std::isfinite(key)) return false;
    if (p->isClamped()) key=std::clamp(key,p->getMin(),p->getMax());
    if (float(p->getRawValue())!=float(key)) p->setValue(float(key));
    return std::abs(p->getValue()-degrees)<.001;
}

inline bool resetTurns(DzBone *bone,bool &limited) {
    if (!bone) return false;
    bool available=false;
    for (auto *p:rotations(bone)) {
        if (!editable(p) || p->getOwner()!=bone) continue;
        const auto neutral=p->getDefaultValue();
        const auto key=p->isClamped()?std::clamp(neutral,p->getMin(),p->getMax()):neutral;
        if (p->getRawValue()!=key) p->setValue(float(key));
        if (std::abs(p->getRawValue()-neutral)>.001) limited=true;
        available=true;
    }
    return available;
}

inline bool canTurn(DzNode *n) {
    if (!n) return false;
    for (auto *p:rotations(n))
        if (!editable(p) || p->getOwner()!=n) return false;
    return true;
}
inline bool hasTurnAxis(DzNode *n) {
    if (!n) return false;
    for (auto *p:rotations(n))
        if (editable(p) && p->getOwner()==n) return true;
    return false;
}
inline bool canMove(DzNode *n) {
    if (!n) return false;
    for (auto *p:{n->getXPosControl(),n->getYPosControl(),n->getZPosControl()})
        if (!editable(p) || p->getOwner()!=n) return false;
    return true;
}
inline bool turnTo(DzNode *n,const QQuaternion &q) {
    if (!canTurn(n)) return false;
    n->setWSRot(DzQuat(-q.x(),-q.y(),-q.z(),q.scalar()));
    return std::abs(QQuaternion::dotProduct(worldRotation(n),q))>.999995f;
}
// A hinge often exposes only Bend. Project the requested rotation onto
// the available local axes, using DAZ's own joint orientation and order.
// Evaluate candidate angles in memory, never write to locked channels.
inline bool turnAvailable(DzNode *n,QQuaternion goal) {
    if (canTurn(n)) return turnTo(n,goal);
    if (!hasTurnAxis(n)) return false;
    const auto controls=rotations(n);
    constexpr double rad=.017453292519943295;
    DzVec3 angles;
    for (int j=0;j<3;++j) {
        if (!controls[j]) return false;
        angles[j]=controls[j]->getValue()*rad;
    }
    const auto target=fromDaz(n->getLocalRot())*worldRotation(n).conjugated()*goal;
    bool reached=true;
    for (int j=0;j<3;++j) {
        auto *p=controls[j];
        if (!editable(p) || p->getOwner()!=n) continue;
        const auto local=fromDaz(n->calcLocalRotation(angles));
        auto test=angles;
        test[j]+=.1f;
        auto axis=(fromDaz(n->calcLocalRotation(test))*local.conjugated()).normalized();
        if (axis.scalar()<0) axis=-axis;
        auto change=target*local.conjugated();
        if (change.scalar()<0) change=-change;
        const auto v=QVector3D::dotProduct(change.vector(),axis.vector().normalized());
        const double delta=2.*std::atan2(v,change.scalar());
        if (!writeAngle(p,p->getValue()+delta/rad)) reached=false;
        angles[j]=p->getValue()*rad;
    }
    return reached;
}

inline bool moveTo(DzNode *n,QVector3D point) {
    if (!canMove(n)) return false;
    n->setWSPos(DzVec3(point.x(),point.y(),point.z()));
    return (position(n->getWSPos())-point).length()<.01f;
}

// Repeated constraint trials must be evaluated relative to the original drag.
// This snapshot is transient. DAZ itself owns cancellation and undo history.
class StartValues {
    struct Entry { QPointer<DzFloatProperty> control; double value; };
    std::vector<Entry> values;
public:
    void clear() { values.clear(); }
    void remember(DzNode *n,bool translation=false) {
        if (!n) return;
        auto add=[&](DzFloatProperty *p) {
            if (editable(p) && p->getOwner()==n) values.push_back({p,p->getValue()});
        };
        for (auto *p:rotations(n)) add(p);
        if (translation)
            for (auto *p:{n->getXPosControl(),n->getYPosControl(),n->getZPosControl()}) add(p);
    }
    void restore() const {
        for (const auto &e:values) if (e.control) writeAngle(e.control,e.value);
    }
};

// Moving the figure uses its own DAZ transform. Rotate about the visible hip,
// even when the figure origin is at the floor or has a transformed parent.
class FigureMove {
    QPointer<DzSkeleton> actor;
    QPointer<DzBone> hip;
    QQuaternion rotation;
    QVector3D origin, pivot;
public:
    bool begin(const Rig &rig,bool turn) {
        if (!rig.actor || !rig.hip || rig.actor->getFollowTarget() || !canMove(rig.actor)
            || (turn && !canTurn(rig.actor))) return false;
        actor=rig.actor;
        hip=rig.hip;
        rotation=worldRotation(actor);
        origin=position(actor->getWSPos());
        pivot=position(hip->getWSPos());
        return true;
    }
    bool translate(QVector3D p) { return moveTo(actor,origin+(p-pivot)); }
    bool rotate(QQuaternion delta) {
        const bool turned=turnTo(actor,delta*rotation);
        const auto correction=pivot-position(hip->getWSPos());
        return moveTo(actor,position(actor->getWSPos())+correction) && turned;
    }
};

class EndTurn {
    QPointer<DzBone> tip, forearm;
    QQuaternion start, lower;
    QVector3D axis, wrist;
    StartValues lowerStart;
public:
    bool begin(const Chain &chain,bool arm) {
        if (!chain.valid() || !canTurn(chain.tip)) return false;
        tip=chain.tip;
        start=worldRotation(tip);
        forearm=arm && hasTurnAxis(chain.lower) ? chain.lower.data() : nullptr;
        lowerStart.clear();
        if (forearm) {
            lowerStart.remember(forearm);
            lower=worldRotation(forearm);
            wrist=position(tip->getWSPos());
            axis=(wrist-position(forearm->getWSPos())).normalized();
        }
        return true;
    }
    bool apply(QQuaternion delta) {
        if (forearm) {
            // Axial roll comes primarily from the forearm. A twist about its
            // actual centreline leaves the wrist position fixed.
            QQuaternion twist(delta.scalar(),axis*QVector3D::dotProduct(axis,delta.vector()));
            if (twist.lengthSquared()<1.e-7f) twist=QQuaternion();
            turnAvailable(forearm,QQuaternion::slerp(QQuaternion(),twist.normalized(),.85f)*lower);
            if ((position(tip->getWSPos())-wrist).length()>.01f) lowerStart.restore();
        }
        return turnTo(tip,delta*start);
    }
};

// A reaching arm protracts and raises the clavicle slightly. Work in the
// parent's frame, with the original pose as the zero of the gesture.
class ShoulderFollow {
    QPointer<DzBone> collar;
    QQuaternion start, frame;
    QVector3D socket, initial;
    float reach=0;
    QVector3D response(QVector3D end) const {
        const auto v=frame.conjugated().rotatedVector((end-socket)/reach);
        return {0,std::clamp(v.y()+.45f,0.f,1.3f)*.28f,std::clamp(v.z(),-.4f,1.f)*.32f};
    }
public:
    void begin(const Chain &c,float length) {
        collar=canTurn(c.collar) ? c.collar.data() : nullptr;
        if (!collar) return;
        start=worldRotation(collar);
        frame=worldRotation(collar->getNodeParent());
        socket=position(c.upper->getWSPos());
        reach=length;
        initial=response(position(c.tip->getWSPos()));
    }
    bool apply(QVector3D target) {
        if (!collar) return false;
        const auto lever=(socket-position(collar->getWSPos())).normalized();
        const auto goal=lever+frame.rotatedVector(response(target)-initial);
        turnTo(collar,QQuaternion::rotationTo(lever,goal.normalized())*start);
        return true;
    }
};

// Reflect relative rotations through the torso's sagittal plane. A joint with
// a fixed axis uses matching local channels, leaving all locked values intact.
inline bool mirrorLimb(const Rig &rig,int index,bool &limited) {
    const auto &a=rig.limbs[index], &b=rig.limbs[index^1];
    if (!a.valid() || !b.valid()) return false;
    auto *parent=(a.collar?a.collar:a.upper)->getNodeParent();
    if (!parent || parent!=(b.collar?b.collar:b.upper)->getNodeParent()) return false;
    const auto frame=worldRotation(parent);
    bool moved=false;
    auto reflect=[&](DzBone *src,DzBone *dst) {
        if (!src || !dst) return;
        if (canTurn(dst)) {
            const auto q=frame.conjugated()*worldRotation(src);
            if (!turnTo(dst,frame*QQuaternion(q.scalar(),q.x(),-q.y(),-q.z()))) limited=true;
            moved=true;
        } else {
            const auto from=rotations(src),to=rotations(dst);
            for (int i=0;i<3;i++) {
                if (!from[i] || !editable(to[i]) || to[i]->getOwner()!=dst) continue;
                if (!writeAngle(to[i],(i==0?1.:-1.)*from[i]->getValue())) limited=true;
                moved=true;
            }
        }
    };
    reflect(a.collar,b.collar);
    reflect(a.upper,b.upper);
    reflect(a.lower,b.lower);
    reflect(a.tip,b.tip);
    return moved;
}

} // namespace direct
