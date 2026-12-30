#pragma once
#include "direct_motion.h"
#include "direct_body.h"
#include <array>

namespace direct {

// A pin is a mode, not a stored world coordinate. Take a fresh anchor from
// the live scene at the start of each gesture, including after DAZ undo.
class PinnedPose {
    struct Anchor {
        Solver solver;
        Chain chain;
        QVector3D point;
        QQuaternion orientation;
        bool hinge=false;
        float min() const { return hinge?solver.upperReach():solver.minReach(); }
        float max() const { return hinge?solver.upperReach():solver.maxReach(); }
        bool solve() {
            if (hinge) return solver.anchorHinge();
            solver.apply(point,0,true);
            if ((position(chain.tip->getWSPos())-point).length()>.025f) return false;
            return !canTurn(chain.tip) || turnTo(chain.tip,orientation);
        }
    };
    QPointer<DzBone> hip;
    StartValues start;
    std::array<Anchor,4> anchors;
    int count=0;
    UpperBody body;
    QVector3D origin;
    std::array<double,3> angles{};
    bool torso=false, turning=false;
    float radius=0;

    // Project the requested hip translation onto the intersection of the
    // pinned limbs' reach intervals. A pinned elbow or knee lies on a sphere.
    QVector3D reachable(QVector3D target) const {
        const auto current=position(hip->getWSPos());
        std::array<QVector3D,4> centers;
        for (int i=0;i<count;i++)
            centers[i]=anchors[i].point-(position(anchors[i].chain.upper->getWSPos())-current);
        for (int pass=0;pass<14;pass++) {
            const auto before=target;
            for (int i=0;i<count;i++) {
                const auto &a=anchors[i];
                const auto dir=target-centers[i];
                const float d=dir.length();
                const float r=std::clamp(d,a.min(),a.max());
                if (d!=r) target=centers[i]+(d>.001f?dir/d:(origin-centers[i]).normalized())*r;
            }
            if ((before-target).lengthSquared()<1.e-8f) break;
        }
        return target;
    }
    bool pose(QVector3D target,QPointF offset,double wheel,bool &limited) {
        if (torso) {
            if (!body.apply(offset,wheel)) limited=true;
        } else {
            if (turning) {
                const auto r=rotations(hip);
                const double changes[]={offset.y()*.32,wheel,-offset.x()*.32};
                for (int i=0;i<3;++i)
                    if (!writeAngle(r[i],angles[i]+changes[i])) limited=true;
            }
            const auto next=reachable(target);
            if (!moveTo(hip,next) || (next-target).length()>.02f) limited=true;
        }
        for (int i=0;i<count;i++) if (!anchors[i].solve()) return false;
        return true;
    }
public:
    static constexpr int Handle=10;
    bool begin(const Rig &rig,int id,bool turn,unsigned pins,const Projection &camera) {
        torso=id==UpperBody::Torso;
        turning=turn;
        hip=rig.hip;
        start.clear();
        count=0;
        radius=0;
        if (torso) {
            if (!body.begin(rig,id,camera)) return false;
            for (auto &b:rig.spine) start.remember(b);
        } else {
            if (!rig.hasHip()) return false;
            origin=position(hip->getWSPos());
            start.remember(hip,true);
            const auto r=rotations(hip);
            for (int i=0;i<3;++i) {
                if (!r[i]) return false;
                angles[i]=r[i]->getValue();
            }
        }
        for (int i=0;i<(torso?2:4);++i) {
            const auto &c=rig.limbs[i];
            if (!c.valid()) continue;
            const auto root=position(c.upper->getWSPos()),mid=position(c.lower->getWSPos());
            const auto tip=position(c.tip->getWSPos());
            radius=std::max(radius,(root-mid).length()+(mid-tip).length());
            if (!(pins & (0x11u<<i))) continue;
            auto &a=anchors[count++];
            if (!a.solver.begin(c.upper,c.lower,c.tip,i>=2)) return false;
            a.chain=c;
            a.hinge=pins & (0x10u<<i);
            a.point=a.hinge?mid:tip;
            a.orientation=worldRotation(c.tip);
            start.remember(c.upper);
            start.remember(c.lower);
            start.remember(c.tip);
        }
        return true;
    }
    float reach() const { return radius; }
    bool apply(QVector3D target,QPointF delta,double wheel) {
        if (turning) target=origin;
        if ((torso || turning ? delta.isNull() && wheel==0 : (target-origin).lengthSquared()<1.e-7f)) {
            start.restore();
            return true;
        }
        bool limited=false;
        if (pose(target,delta,wheel,limited)) return !limited;
        // If the native angle limits prevent a world lock, back off along
        // this exact gesture. Never keep a failed trial or slide a pin.
        float lo=0, hi=1;
        auto attempt=[&](float t) {
            start.restore();
            return pose(origin+(target-origin)*t,delta*t,wheel*t,limited);
        };
        for (int i=0;i<7;i++) {
            const float t=(lo+hi)*.5f;
            if (attempt(t)) lo=t; else hi=t;
        }
        if (!lo || !attempt(lo)) start.restore();
        return false;
    }
};

} // namespace direct
