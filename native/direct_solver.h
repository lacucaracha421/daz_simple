#pragma once

#include "dzbone.h"
#include "dzfloatproperty.h"
#include "dzquat.h"
#include "dzskeleton.h"
#include "dzvec3.h"
#include <QQuaternion>
#include <QVector3D>
#include <algorithm>
#include <cmath>

namespace direct {

// Capture once per drag. All positions are in DAZ world centimetres. The caller
// owns the bone lifetimes, undo transaction and final scene refresh.
class Solver {
    using V = QVector3D;
    using Q = QQuaternion;
    struct Points {
        V mid, tip;
        Points operator-(const Points& p) const { return {mid-p.mid,tip-p.tip}; }
        double dot(const Points& p) const {
            return V::dotProduct(mid,p.mid) + V::dotProduct(tip,p.tip);
        }
        double squared() const { return dot(*this); }
    };
    struct Channel {
        DzFloatProperty* property = nullptr;
        float initial = 0;
        bool available() const {
            return !property->isLocked() && (!property->isClamped() || property->getMin()<property->getMax());
        }
        float read() const { return float(property->getValue()); }
        float bounded(float v) const {
            return property->isClamped()
                ? std::clamp(v,float(property->getMin()),float(property->getMax())) : v;
        }
        void write(float value) const {
            if(!available() || value==read()) return;
            value=bounded(value);
            if(value!=read()) property->setValue(value);
        }
    };

    DzBone* bones[3]{};
    Channel axes[6]{};
    Q initialRot[2];
    V root, line, pole;
    Points start;
    float upperLength=0, lowerLength=0, minimum=0, maximum=0;
    bool active=false;

    static bool below(DzBone* child, DzBone* ancestor) {
        for(auto* p=child->getNodeParent();p;p=p->getNodeParent())
            if(p==ancestor) return true;
        return false;
    }
    static V position(DzNode* node) {
        const auto p=node->getWSPos();
        return {p[0],p[1],p[2]};
    }
    static Q rotation(DzNode* node) {
        // DAZ's world quaternion rotates in the opposite sense to Qt's.
        const auto q=node->getWSRot();
        return Q(float(q[3]),-float(q[0]),-float(q[1]),-float(q[2])).normalized();
    }
    static Q turn(V axis,float radians) {
        return Q(std::cos(radians*.5f),axis*std::sin(radians*.5f));
    }
    static Q swing(V from,V to,V oppositeAxis) {
        const V axis=V::crossProduct(from,to);
        const float sine=axis.length(), cosine=V::dotProduct(from,to);
        if(sine<1.e-7f) return cosine>=0 ? Q() : Q(0,oppositeAxis);
        return turn(axis/sine,std::atan2(sine,cosine));
    }
    Points measured() const { return {position(bones[1]),position(bones[2])}; }
    void setRotation(int bone,Q q) {
        // setWSRot writes all three axes. When any one is fixed, leave that
        // joint to the constrained pass, seeded from its original free axes.
        auto* channel=&axes[3*bone];
        if(!channel[0].available() || !channel[1].available() || !channel[2].available()) {
            for(int j=0;j<3;++j)
                if(channel[j].available()) channel[j].write(channel[j].initial);
            return;
        }
        bones[bone]->setWSRot(DzQuat(-q.x(),-q.y(),-q.z(),q.scalar()));
    }

    // Solve the damped normal equations for the available rotation channels.
    // Positive diagonal damping also handles nearly straight limbs.
    static void increments(const Points* jacobian,int count,const Points& error,
                           double damping,double* delta) {
        double matrix[6][6]{};
        for(int i=0;i<count;++i) {
            delta[i]=jacobian[i].dot(error);
            for(int j=0;j<count;++j) matrix[i][j]=jacobian[i].dot(jacobian[j]);
            matrix[i][i]+=damping;
        }
        for(int i=0;i<count;++i) {
            const double pivot=matrix[i][i];
            for(int j=i;j<count;++j) matrix[i][j]/=pivot;
            delta[i]/=pivot;
            for(int k=0;k<count;++k) if(k!=i) {
                const double scale=matrix[k][i];
                for(int j=i;j<count;++j) matrix[k][j]-=scale*matrix[i][j];
                delta[k]-=scale*delta[i];
            }
        }
    }
    double refine(const Points& goal,int firstAxis=0) {
        Points current=measured();
        double residual=(goal-current).squared();
        if(residual<1.e-6) return residual;
        const Channel* channels[6];
        int count=0;
        for(int i=firstAxis;i<6;++i) if(axes[i].available()) channels[count++]=&axes[i];
        // Probe the actual skeleton, including any intervening twist bones.
        // Values are degrees. At a limit take the derivative towards the interior.
        for(int pass=0;pass<9 && residual>1.e-8;++pass) {
            float values[6];
            Points jacobian[6]{};
            for(int i=0;i<count;++i) {
                const auto& c=*channels[i];
                values[i]=c.read();
                const float plus=c.bounded(values[i]+.08f), minus=c.bounded(values[i]-.08f);
                const float step=plus-values[i]>=values[i]-minus ? plus : minus;
                const float dv=step-values[i];
                if(std::abs(dv)<1.e-6f) continue;
                c.write(step);
                const Points change=measured()-current;
                c.write(values[i]);
                jacobian[i]={change.mid/dv,change.tip/dv};
            }
            double delta[6];
            increments(jacobian,count,goal-current,4.e-9*maximum*maximum,delta);
            // Keep the direction of the coupled step. Independent caps can
            // turn a valid elbow correction into a move away from the target.
            double largest=18.;
            for(int i=0;i<count;++i) largest=std::max(largest,std::abs(delta[i]));
            double scale=18./largest, next=residual;
            for(int attempt=0;attempt<3;++attempt,scale*=.5) {
                for(int i=0;i<count;++i) channels[i]->write(values[i]+float(scale*delta[i]));
                current=measured();
                next=(goal-current).squared();
                if(next<residual) break;
            }
            if(!(next<residual)) {
                for(int i=0;i<count;++i) channels[i]->write(values[i]);
                break;
            }
            residual=next;
        }
        return residual;
    }

public:
    bool begin(DzBone* upper,DzBone* lower,DzBone* tip,bool leg) {
        active=false;
        if(!upper || !lower || !tip || !below(lower,upper) || !below(tip,lower)) return false;
        auto* actor=upper->getSkeleton();
        if(!actor || lower->getSkeleton()!=actor || tip->getSkeleton()!=actor) return false;
        bones[0]=upper; bones[1]=lower; bones[2]=tip;
        root=position(upper);
        start=measured();
        upperLength=(start.mid-root).length();
        lowerLength=(start.tip-start.mid).length();
        const float distance=(start.tip-root).length();
        if(!(upperLength>.001f && lowerLength>.001f && distance>.001f)) return false;
        maximum=std::max(distance,upperLength+lowerLength);
        if(!std::isfinite(maximum)) return false;
        // Only the difference of the segment lengths and a small singularity
        // margin constrain a deep fold. The rig sets its own bend limits.
        minimum=std::min(distance,std::abs(upperLength-lowerLength)+maximum*.003f);
        line=(start.tip-root)/distance;
        auto radial=[&](V v){ return v-line*V::dotProduct(line,v); };
        pole=radial(start.mid-root);
        if(pole.length()<maximum*1.e-5f) {
            // A straight limb has no unique bend plane. Use the figure's
            // facing direction, independent of the camera or scene orientation.
            const Q facing=rotation(actor);
            pole=radial(facing.rotatedVector(V(0,0,leg?1.f:-1.f)));
            if(pole.lengthSquared()<1.e-4f) pole=radial(facing.rotatedVector(V(1,0,0)));
        }
        pole.normalize();
        bool movable=false;
        for(int i=0;i<2;++i) {
            auto* b=bones[i];
            initialRot[i]=rotation(b);
            DzFloatProperty* controls[]={b->getXRotControl(),b->getYRotControl(),b->getZRotControl()};
            for(int j=0;j<3;++j) {
                if(!controls[j] || controls[j]->isAlias()) return false;
                auto& c=axes[3*i+j];
                c.property=controls[j];
                c.initial=c.read();
                if(!std::isfinite(c.initial)) return false;
                movable|=c.available();
            }
        }
        active=movable;
        return active;
    }

    float minReach() const { return minimum; }
    float maxReach() const { return maximum; }

    float upperReach() const { return upperLength; }

    // Hold the elbow/knee in space when its parent moves. Keep the world
    // direction below it as close as the unlocked channels allow.
    bool anchorHinge() {
        const V pivot=position(bones[0]);
        const V dir=(start.mid-pivot).normalized();
        if(dir.isNull()) return false;
        setRotation(0,swing((start.mid-root).normalized(),dir,pole)*initialRot[0]);
        setRotation(1,initialRot[1]);
        return (position(bones[1])-start.mid).length()<.025f;
    }

    // Move the end around the hinge, leaving the upper segment untouched.
    bool aimLower(V target) {
        const V dir=(target-start.mid).normalized();
        if(dir.isNull()) return false;
        const V from=(start.tip-start.mid).normalized();
        setRotation(1,swing(from,dir,V::crossProduct(pole,line).normalized())*initialRot[1]);
        const Points goal{start.mid,start.mid+dir*lowerLength};
        return refine(goal,3)<1.e-4;
    }
    bool fold(float degrees) {
        V a=(start.mid-root).normalized(), b=(start.tip-start.mid).normalized();
        const V axis=V::crossProduct(pole,line).normalized();
        const float current=std::acos(std::clamp(V::dotProduct(a,b),-1.f,1.f))*57.29578f;
        const float wanted=current+degrees;
        const float angle=std::clamp(wanted,0.f,179.f);
        const V dir=Q::fromAxisAndAngle(axis,angle-current).rotatedVector(b);
        return aimLower(start.mid+dir*lowerLength) && wanted==angle;
    }

    // For a planted foot, the thigh socket moves with the pelvis but the
    // starting bend plane, lengths and world rotations remain the reference.
    // The requested swivel is relative to the start of this drag, in radians.
    // A limited drag still updates the limb, returning false for the caller's UI.
    bool apply(QVector3D target,float swivelRad,bool planted=false) {
        if(!active || !std::isfinite(swivelRad)) return false;
        const V pivot=planted ? position(bones[0]) : root;
        const V offset=target-pivot;
        const float requested=offset.length();
        if(!std::isfinite(requested)) return false;
        if(!planted && target==start.tip && swivelRad==0) {
            for(const auto& c:axes) if(c.available()) c.write(c.initial);
            return (start-measured()).squared()<1.e-4;
        }
        const float distance=std::clamp(requested,minimum,maximum);
        const V direction=requested>.0001f ? offset/requested : line;
        const Q transport=turn(direction,swivelRad)*swing(line,direction,pole);
        const V bend=transport.rotatedVector(pole);
        const double a=upperLength,b=lowerLength,d=distance;
        const double along=(a*a-b*b+d*d)/(2*d);
        const double height=std::sqrt(std::max(0.,a*a-along*along));
        const Points goal{pivot+direction*float(along)+bend*float(height),pivot+direction*distance};

        // Carry the original bend plane and each bone's twist. Rotate within
        // the transported plane only as much as the change of reach requires.
        const V hinge=V::crossProduct(bend,direction).normalized();
        auto orient=[&](int i,V before,V after) {
            const Q delta=swing(transport.rotatedVector(before.normalized()),after.normalized(),hinge);
            setRotation(i,delta*transport*initialRot[i]);
        };
        orient(0,start.mid-root,goal.mid-pivot);
        orient(1,start.tip-start.mid,goal.tip-goal.mid);
        const double error=refine(goal);
        return requested==distance && error<1.e-4;
    }
};

} // namespace direct
