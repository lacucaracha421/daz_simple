#pragma once

#include "direct_rig.h"
#include "direct_projection.h"
#include "dzfloatproperty.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace direct {

// Unlike a wrist, the head and chest turn about a chain of pivots. Drive
// existing rotation channels only; never translate the hip or the figure.
class UpperBody {
    struct Axis {
        QPointer<DzFloatProperty> property;
        double initial, weight;
        bool writable() const {
            return property && !property->isAlias() && !property->isLocked()
                && (!property->isClamped() || property->getMin()<property->getMax());
        }
    };
    std::array<std::vector<Axis>,3> axes;
    bool head = false;
    double sensitivity = 0;

    // Use the length along the spine instead of the head bone's endpoint:
    // otherwise a short facial rig and a long head bone give different handles.
    static float length(const Rig &rig) {
        float sum=0;
        auto previous=position(rig.spine.front()->getWSPos());
        auto add=[&](DzBone *joint) {
            const auto next=position(joint->getWSPos());
            sum+=(next-previous).length();
            previous=next;
        };
        for (auto &bone:rig.spine) add(bone);
        for (auto &bone:rig.neck) add(bone);
        add(rig.head);
        return sum;
    }
    bool rotate(int i,double amount,double low,double high) {
        auto &channels=axes[i];
        double initial=0, weights=0;
        for (const auto &c:channels) {
            initial+=c.initial;
            if (c.writable()) weights+=c.weight;
        }
        // A loaded pose can exceed our comfortable range. Never snap it back
        // on press, and always allow a move back toward neutral.
        double delta=std::clamp(amount,std::min(0.,low-initial),std::max(0.,high-initial));
        // Redistribute the remainder when a small chest or neck joint hits
        // its DAZ limit. Compute the allocation before writing any properties.
        std::vector<double> turns(channels.size(),0.);
        double remaining=delta;
        for (size_t pass=0;pass<channels.size() && weights>0;++pass) {
            double used=0,freeWeight=0;
            for (size_t j=0;j<channels.size();++j) {
                const auto &c=channels[j];
                if (!c.writable()) continue;
                auto p=c.property.data();
                const double v=c.initial+turns[j];
                if (p->isClamped() && (remaining>0?v>=p->getMax()-1.e-7:v<=p->getMin()+1.e-7)) continue;
                double next=v+remaining*c.weight/weights;
                if (p->isClamped()) next=std::clamp(next,p->getMin(),p->getMax());
                used+=next-v;
                turns[j]=next-c.initial;
                if (!p->isClamped() || (remaining>0?next<p->getMax():next>p->getMin()))
                    freeWeight+=c.weight;
            }
            remaining-=used;
            if (std::abs(remaining)<1.e-6) break;
            weights=freeWeight;
        }
        double consumed=0;
        for (size_t j=0;j<channels.size();++j) {
            const auto &c=channels[j];
            if (!c.writable()) continue;
            auto p=c.property.data();
            const double next=c.initial+turns[j];
            if (std::abs(p->getValue()-next)>1.e-5) p->setValue(next);
            consumed+=p->getValue()-c.initial;
        }
        return std::abs(amount-consumed)<.01;
    }
public:
    static constexpr int Torso=8, Head=9;

    static QVector3D anchor(const Rig &rig,int id) {
        DzBone *joint=id==Head ? rig.head.data() : rig.spine.back().data();
        auto q=joint->getWSRot();
        const QQuaternion rotation(q.getW(),-q.getX(),-q.getY(),-q.getZ());
        const auto start=position(joint->getWSPos());
        const float scale=length(rig);
        if (id==Head)
            return start+rotation.rotatedVector(QVector3D(0,.115f,.17f)*scale);
        const auto neck=position((rig.neck.empty()?rig.head:rig.neck.front())->getWSPos());
        return start+(neck-start)*.45f+rotation.rotatedVector({0,0,.16f*scale});
    }
    bool begin(const Rig &rig,int id,const Projection &camera) {
        if (!rig.hasBody()) return false;
        head=id==Head;
        const float scale=length(rig);
        QVector3D marker=anchor(rig,id), next;
        if (!(scale>.01f) || !camera.pull(marker,{1,0},0,next)) return false;
        // Scale by camera zoom and body size, with a fine-control floor for close-ups.
        double angular=57.29578*(next-marker).length()/scale;
        sensitivity=head ? std::clamp(angular*2.9,.16,.65) : std::clamp(angular*1.72,.12,.45);
        for (auto &v:axes) v.clear();
        bool movable=false;
        auto bind=[&](DzBone *bone,double weight) {
            DzFloatProperty *rot[]={bone->getXRotControl(),bone->getYRotControl(),bone->getZRotControl()};
            for (int axis=0;axis<3;++axis) {
                if (!rot[axis] || !std::isfinite(rot[axis]->getValue())) continue;
                axes[axis].push_back({rot[axis],rot[axis]->getValue(),weight});
                movable |= axes[axis].back().writable();
            }
        };
        if (head) {
            for (auto &n:rig.neck) bind(n,1.);
            bind(rig.head,std::max(1.,.75*rig.neck.size()));
        } else {
            // The lower back contributes more flexion than the rib cage.
            for (size_t j=0;j<rig.spine.size();++j)
                bind(rig.spine[j],1.3-.6*double(j)/std::max<size_t>(1,rig.spine.size()-1));
        }
        return movable;
    }
    bool apply(QPointF delta,double wheel) {
        const double x=delta.x()*sensitivity, y=delta.y()*sensitivity;
        const bool pitch=rotate(0,y,head?-60.:-55.,head?75.:115.);
        const bool yaw=rotate(1,head?x:wheel,head?-70.:-60.,head?70.:60.);
        const bool roll=rotate(2,head?-wheel:-x,head?-35.:-40.,head?35.:40.);
        return pitch && yaw && roll;
    }
};
} // namespace direct
