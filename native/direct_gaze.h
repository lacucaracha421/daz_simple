#pragma once
#include "direct_motion.h"
#include "dzbasiccamera.h"

namespace direct {

// Angular coordinates are head-relative. +X is screen right in the front
// view. A gaze is a one-shot pose, never a persistent Point At relationship.
class Gaze {
    static constexpr float horizontal=28, up=18, down=22;
    const Rig &rig;
    static QVector3D forward(DzBone *eye) {
        const auto dir=(position(eye->getEndPoint())-position(eye->getOrigin())).normalized();
        // Some rigs draw a vertical eye bone instead of an optical axis.
        return dir.z()>.95f?dir:QVector3D(0,0,1);
    }
    static QPointF angles(QVector3D dir) {
        return {qRadiansToDegrees(std::atan2(dir.x(),dir.z())),
                qRadiansToDegrees(std::atan2(-dir.y(),std::hypot(dir.x(),dir.z())))};
    }
    static QPointF unit(QPointF degrees) {
        return {degrees.x()/horizontal,degrees.y()/(degrees.y()<0?up:down)};
    }
    static QVector3D ray(QPointF pad,bool &limited) {
        const auto r=std::hypot(pad.x(),pad.y());
        if (r>1) { pad/=r; limited=true; }
        const auto x=qDegreesToRadians(float(pad.x())*horizontal);
        const auto y=qDegreesToRadians(float(pad.y())*(pad.y()<0?up:down));
        return {std::sin(x)*std::cos(y),-std::sin(y),std::cos(x)*std::cos(y)};
    }
    static bool usable(DzBone *eye) {
        return eye && !(eye->getPointAtTarget() && eye->getPointAtStrength()>0) && hasTurnAxis(eye);
    }

    // Project onto the two swing axes in the rig's own rotation order.
    // calcLocalRotation is evaluated in memory. Only the final bounded
    // channels reach DAZ, so no trial rotations, roll or helper nodes leak.
    static bool aim(DzBone *eye,QVector3D goal,bool &limited) {
        const auto controls=rotations(eye);
        const auto front=forward(eye);
        int roll=0;
        float best=-1;
        DzVec3 values(0,0,0);
        bool free[3]{};
        for (int i=0;i<3;++i) {
            auto *p=controls[i];
            if (!p) return false;
            free[i]=editable(p) && p->getOwner()==eye;
            values[i]=qDegreesToRadians(float(free[i]?p->getDefaultValue():p->getValue()));
            DzVec3 test(0,0,0);
            test[i]=.1f;
            auto axis=fromDaz(eye->calcLocalRotation(test)).vector().normalized();
            const float dot=std::abs(QVector3D::dotProduct(axis,front));
            if (dot>best) { roll=i; best=dot; }
        }
        if (!free[(roll+1)%3] && !free[(roll+2)%3]) return false;
        for (int pass=0;pass<5;pass++) {
            for (int i=0;i<3;++i) {
                if (!free[i] || i==roll) continue;
                const auto q=fromDaz(eye->calcLocalRotation(values));
                const auto dir=q.rotatedVector(front);
                auto test=values;
                test[i]+=.05f;
                auto diff=fromDaz(eye->calcLocalRotation(test))*q.conjugated();
                if (diff.scalar()<0) diff=-diff;
                const auto axis=diff.vector().normalized();
                const auto side=QVector3D::crossProduct(axis,dir);
                const auto plane=QVector3D::crossProduct(side,axis);
                const auto delta=std::atan2(QVector3D::dotProduct(goal,side),QVector3D::dotProduct(goal,plane));
                auto *p=controls[i];
                const auto bound=qDegreesToRadians(35.f);
                auto next=std::clamp(values[i]+delta,-bound,bound);
                if (p->isClamped())
                    next=std::clamp(next,qDegreesToRadians(float(p->getMin())),qDegreesToRadians(float(p->getMax())));
                values[i]=next;
            }
        }
        for (int i=0;i<3;++i) if (free[i])
            if (!poseAngle(controls[i],qRadiansToDegrees(values[i]))) limited=true;
        const auto actual=fromDaz(eye->getLocalRot()).rotatedVector(front);
        if ((actual-goal).length()>.002f) limited=true;
        return true;
    }
    bool steer(QVector3D direction,float distance,QVector3D center,bool &limited) const {
        const auto head=worldRotation(rig.head);
        bool moved=false;
        for (auto &eye:rig.eyes) {
            if (!usable(eye)) { limited=true; continue; }
            auto wanted=direction;
            if (distance>0) {
                // The common target gives the two eyes distinct sight lines.
                const auto offset=head.conjugated().rotatedVector(position(eye->getWSPos())-center);
                wanted=ray(unit(angles(direction*distance-offset)),limited);
            }
            const auto local=worldRotation(eye->getNodeParent()).conjugated()*head;
            if (aim(eye,local.rotatedVector(wanted),limited)) moved=true;
            else limited=true;
        }
        return moved;
    }

public:
    explicit Gaze(const Rig &r) : rig(r) {}
    bool available() const { return rig.head && (usable(rig.eyes[0]) || usable(rig.eyes[1])); }
    QPointF pad() const {
        if (!available()) return {};
        QVector3D sum;
        for (auto &eye:rig.eyes) if (usable(eye))
            sum+=worldRotation(eye).rotatedVector(forward(eye));
        return unit(angles(worldRotation(rig.head).conjugated().rotatedVector(sum)));
    }
    bool manual(QPointF pad,bool &limited) const {
        if (!available()) return false;
        return steer(ray(pad,limited),0,{},limited);
    }
    bool camera(DzCamera *cam,bool &limited) const {
        if (!cam || !available()) return false;
        auto *basic=qobject_cast<DzBasicCamera*>(cam);
        const bool perspective=basic?basic->isPerspective():cam->getType()==DzCamera::PerspectiveCamera;
        auto left=rig.eyes[0],right=rig.eyes[1];
        if (!left) left=right;
        if (!right) right=left;
        const auto a=position(left->getWSPos()),b=position(right->getWSPos());
        const auto center=(a+b)*.5f;
        const auto target=perspective?position(cam->getWSPos())-center:
                                      worldRotation(cam).rotatedVector({0,0,1});
        const auto local=worldRotation(rig.head).conjugated().rotatedVector(target);
        if (!(local.z()>0)) return false;
        // At macro distances keep vergence comfortable even inside the face.
        const float minimum=5.f*(a-b).length();
        const float distance=perspective?std::max(minimum,target.length()):0;
        if (perspective && target.length()<minimum) limited=true;
        return steer(ray(unit(angles(local)),limited),distance,center,limited);
    }
    bool reset(bool &limited) const {
        bool moved=false;
        for (auto &eye:rig.eyes) if (usable(eye)) moved|=resetTurns(eye,limited);
        return moved;
    }
};

} // namespace direct
