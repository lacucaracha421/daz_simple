#pragma once
#include "direct_hand.h"

namespace direct {

// The HUD always reads the pose, including poses made outside Direct Pose.
// No slider state needs to be copied, saved, or replayed on DAZ undo.
struct FingerValue {
    float value=0,low=0,high=0;
    bool enabled() const { return high>low; }
    float unit(float v) const { return enabled()?std::clamp((v-low)/(high-low),0.f,1.f):0.f; }
    float angle(float t) const { return low+(high-low)*std::clamp(t,0.f,1.f); }
};
enum class FingerEdit { Curl, Spread, Fine };

// A native rig often names a hinge Bend. Converted rigs may instead provide
// three unrestricted figure-space axes. Build the latter's flexion plane
// from the bind landmarks, never the already curled or rotated wrist.
class FingerJoint {
    DzBone *bone=nullptr;
    enum Axis { Bend, Fan, Twist };
    std::array<DzFloatProperty*,3> channel{};
    std::array<float,3> sign{1,1,1};
    QVector3D along,bend,fan;
    bool native=false;

    float read(Axis axis) const {
        if (native) {
            auto *p=channel[axis];
            return p?float(p->getValue()-p->getDefaultValue())*sign[axis]:0.f;
        }
        const auto q=fromDaz(bone->getLocalRot());
        const auto dir=q.rotatedVector(along);
        const float out=QVector3D::dotProduct(dir,bend);
        // Bend * fan * twist keeps the small fan angle in the middle and
        // remains unambiguous even past 90 degrees at a middle knuckle.
        if (axis==Fan) return sign[Fan]*qRadiansToDegrees(std::asin(std::clamp(out,-1.f,1.f)));
        const auto v=axis==Bend?dir:q.conjugated().rotatedVector(bend);
        return sign[axis]*qRadiansToDegrees(std::atan2(-QVector3D::dotProduct(v,fan),
                                  QVector3D::dotProduct(v,axis==Bend?along:bend)));
    }
    bool available(Axis axis) const {
        if (!bone) return false;
        if (native) return editable(channel[axis]) && channel[axis]->getOwner()==bone;
        return !bend.isNull() && (canTurn(bone) || (axis==Bend && hasTurnAxis(bone)));
    }
    bool set(Axis axis,float degrees) const {
        if (native) {
            auto *p=channel[axis];
            return poseAngle(p,p->getDefaultValue()+sign[axis]*degrees);
        }
        const auto turn=[&](Axis a,QVector3D dir) {
            return QQuaternion::fromAxisAndAngle(dir,sign[a]*(axis==a?degrees:read(a)));
        };
        const auto next=turn(Bend,bend)*turn(Fan,fan)*turn(Twist,along);
        return turnAvailable(bone,worldRotation(bone->getNodeParent())*next);
    }

public:
    void bind(DzBone *node,QVector3D normal,QVector3D across,int side,bool thumb) {
        if (!node) return;
        bone=node;
        along=(position(node->getEndPoint())-position(node->getOrigin())).normalized();
        if (thumb) {
            // The thumb folds across the palm toward the other knuckles.
            bend=QVector3D::crossProduct(along,across).normalized();
        } else bend=QVector3D::crossProduct(normal,along).normalized();
        fan=QVector3D::crossProduct(along,bend).normalized();
        sign[Fan]=side?1.f:-1.f;
        sign[Twist]=side?-1.f:1.f;

        const auto props=rotations(node);
        for (int i=0;i<3;++i) {
            auto *p=props[i];
            if (!p) continue;
            const auto label=p->getLabel().toLower();
            const int axis=label=="bend"?Bend:label=="twist"?Twist:
                label=="side-side" || label=="up-down"?Fan:-1;
            if (axis<0) continue;
            channel[axis]=p;
            // Determine positive travel from DAZ's oriented channel, including
            // the reversed signs on mirrored hands.
            DzVec3 test(0,0,0);
            test[i]=.1f;
            const auto actual=fromDaz(node->calcLocalRotation(test)).vector();
            const auto desired=axis==Bend?bend:axis==Fan?fan:along;
            if (QVector3D::dotProduct(actual,desired)<0) sign[axis]*=-1;
            if (p->isClamped() && axis!=Fan && std::abs(p->getMin()+p->getMax())>1.)
                sign[axis]=p->getMax()>-p->getMin()?1.f:-1.f;
        }
        native=channel[Bend]!=nullptr;
    }
    friend class FingerPose;
};

class FingerPose {
    using Joint=FingerJoint;
    std::array<Joint,3> joints;
    bool thumb=false;
    float flexion(int segment) const {
        static constexpr float fingers[]={76,96,63}, thumbs[]={32,52,60};
        return (thumb?thumbs:fingers)[segment];
    }
public:
    FingerPose(const Hand &hand,int digit) : thumb(digit==0) {
        if (!hand.wrist || !hand.digits[digit][0]) return;
        const auto base=position(hand.wrist->getOrigin());
        DzBone *first=nullptr,*last=nullptr;
        for (int i=1;i<5;++i) if (auto *knuckle=hand.digits[i][0].data()) {
            if (!first) first=knuckle;
            last=knuckle;
        }
        QVector3D normal,across;
        if (first && last) {
            const auto a=position(first->getOrigin())-base,b=position(last->getOrigin())-base;
            normal=QVector3D::crossProduct(a,b).normalized()*(hand.side?-1.f:1.f);
            // A thumb wraps over the palm, not through it. Keep the flexion
            // plane on the palmar side, scaled by the knuckle span.
            across=(b-a).normalized()+.65f*(a+b).normalized()-.7f*normal;
        }
        for (int j=0;j<3;++j)
            joints[j].bind(hand.digits[digit][j],normal,across,hand.side,thumb);
    }
    FingerValue value(FingerEdit edit) const {
        if (edit==FingerEdit::Curl) {
            for (int j=0;j<3;j++) if (joints[j].available(Joint::Bend))
                return {100*joints[j].read(Joint::Bend)/flexion(j),-15,100};
            return {};
        }
        const bool spread=edit==FingerEdit::Spread;
        const auto &joint=joints[spread || thumb?0:2];
        const auto axis=spread?Joint::Fan:thumb?Joint::Twist:Joint::Bend;
        if (!joint.available(axis)) return {};
        FingerValue range=spread?FingerValue{0,-20,20}:thumb?FingerValue{0,-15,45}:FingerValue{0,-10,80};
        range.value=joint.read(axis);
        if (joint.native && joint.channel[axis]->isClamped()) {
            auto *p=joint.channel[axis];
            const float a=float(p->getMin()-p->getDefaultValue())*joint.sign[axis];
            const float b=float(p->getMax()-p->getDefaultValue())*joint.sign[axis];
            range.low=std::max(range.low,std::min(a,b));
            range.high=std::min(range.high,std::max(a,b));
        }
        return range;
    }
    bool apply(FingerEdit edit,float t,bool &limited) const {
        const auto range=value(edit);
        if (!range.enabled()) return false;
        const float v=range.angle(t);
        if (edit==FingerEdit::Curl) {
            for (int j=0;j<3;j++) if (joints[j].available(Joint::Bend))
                if (!joints[j].set(Joint::Bend,v*flexion(j)*.01f)) limited=true;
        } else if (edit==FingerEdit::Spread) limited=!joints[0].set(Joint::Fan,v);
        else if (thumb) limited=!joints[0].set(Joint::Twist,v);
        else limited=!joints[2].set(Joint::Bend,v);
        return true;
    }
};

} // namespace direct
