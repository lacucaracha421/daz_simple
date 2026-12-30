#pragma once
#include "direct_motion.h"
#include "direct_skin.h"
#include <limits>

namespace direct {

// Thumb, index, middle, ring and little finger. Accept only connected segments
// of the selected hand, including rigs with intermediate metacarpals.
struct Hand {
    using Row=std::array<QPointer<DzBone>,3>;
    std::array<Row,5> digits{};
    QPointer<DzBone> wrist;
    int side=0;

    bool bind(const Chain &arm,int index) {
        *this=Hand{};
        if (!arm.valid() || index<0 || index>=2) return false;
        wrist=arm.tip;
        side=index;
        int matches[5][3]{};
        for (auto *node:wrist->getNodeChildren(true)) {
            auto *bone=qobject_cast<DzBone*>(node);
            if (!bone || bone->getSkeleton()!=wrist->getSkeleton() || bone->getFollowBone()) continue;
            auto name=bone->getName().toLower().remove('_').remove('.').remove('-');
            if (name.isEmpty()) continue;
            const int segment=name.back().digitValue()-1;
            if (segment<0 || segment>2) continue;
            name.chop(1);
            if (name.endsWith('0')) name.chop(1);
            const int digit=name.endsWith("thumb")?0:name.endsWith("index")?1:
                name.endsWith("middle") || name.endsWith("mid")?2:name.endsWith("ring")?3:
                name.endsWith("pinky") || name.endsWith("little")?4:-1;
            if (digit<0) continue;
            auto &joint=digits[digit][segment];
            joint=++matches[digit][segment]==1?bone:nullptr;
        }
        for (auto &row:digits) {
            for (int i=1;i<3;i++)
                if (!row[i-1] || (row[i] && row[i]->getNodeParent()!=row[i-1])) row[i]=nullptr;
        }
        // A missing or ambiguous digit should not disable the others. Tools
        // that need both outside knuckles check them separately in frame().
        return std::any_of(digits.begin(),digits.end(),[](const Row &r){return r[0]!=nullptr;});
    }
    bool frame(QVector3D &out,QVector3D &forward) const {
        if (!wrist || !digits[1][0] || !digits[4][0]) return false;
        const auto base=position(wrist->getWSPos());
        const auto index=position(digits[1][0]->getWSPos())-base;
        const auto pinky=position(digits[4][0]->getWSPos())-base;
        out=QVector3D::crossProduct(index,pinky).normalized()*(side?-1.f:1.f);
        forward=(index+pinky)*.5f;
        return !out.isNull() && forward.length()>.01f;
    }
    static QVector3D direction(const Row &row,int j) {
        auto *bone=row[j].data();
        if (j<2 && row[j+1])
            return position(row[j+1]->getWSPos())-position(bone->getWSPos());
        return worldRotation(bone).rotatedVector(position(bone->getEndPoint())-position(bone->getOrigin()));
    }
};

// All rotations start from the pose at mouse-down. The wheel controls thumb
// opposition independently; opening and closing do not translate the wrist.
class HandShape {
    Hand hand;
    QVector3D normal;
    std::array<QVector3D,5> axis;
    std::array<std::array<QQuaternion,3>,5> initial;
public:
    bool begin(const Chain &c,int index) {
        QVector3D front;
        if (!hand.bind(c,index) || !hand.frame(normal,front)) return false;
        bool any=false;
        for (int i=0;i<5;i++) {
            const auto &row=hand.digits[i];
            if (!row[0]) continue;
            const auto dir=i==0?Hand::direction(row,0):front;
            axis[i]=QVector3D::crossProduct(normal,dir).normalized();
            for (int j=0;j<3 && row[j];j++) {
                initial[i][j]=worldRotation(row[j]);
                any|=hasTurnAxis(row[j]);
            }
        }
        return any;
    }
    bool apply(QPointF delta,float wheel) {
        bool exact=true;
        for (int i=0;i<5;i++) {
            const auto &row=hand.digits[i];
            if (!row[0] || axis[i].isNull()) continue;
            const float amount=i==0?wheel:float(delta.y())*.42f;
            const float bend=std::clamp(amount,-100.f,105.f);
            const float spread=std::clamp(float(delta.x()),-180.f,180.f)
                              *(hand.side?-1.f:1.f)*(i-2.5f)*.075f;
            if (amount!=bend || std::abs(delta.x())>180) exact=false;
            const auto fan=QQuaternion::fromAxisAndAngle(normal,spread);
            float total=0;
            for (int j=0;j<3 && row[j];j++) {
                if (!hasTurnAxis(row[j])) continue;
                total+=bend*(j==0?.85f:j==1?1.f:.62f);
                const auto q=QQuaternion::fromAxisAndAngle(axis[i],total);
                if (!turnAvailable(row[j],fan*q*initial[i][j])) exact=false;
            }
        }
        return exact;
    }
};

inline bool mirrorFingers(const Hand &from,const Hand &to,bool &limited) {
    if (!from.wrist || !to.wrist) return false;
    bool moved=false;
    for (int i=0;i<5;i++) for (int j=0;j<3;j++) {
        const auto &src=from.digits[i][j], &dst=to.digits[i][j];
        if (!src || !hasTurnAxis(dst)) continue;
        // Mirror each local joint, independent of the two arms, wrists and
        // metacarpals. Use exact channel values only for matching axes.
        const auto q=fromDaz(src->getLocalRot());
        const QQuaternion reflected(q.scalar(),q.x(),-q.y(),-q.z());
        const auto source=rotations(src),target=rotations(dst);
        if (!source[0] || !source[1] || !source[2]) continue;
        const double xyz[]={source[0]->getValue(),-source[1]->getValue(),-source[2]->getValue()};
        const DzVec3 angles(qDegreesToRadians(xyz[0]),qDegreesToRadians(xyz[1]),qDegreesToRadians(xyz[2]));
        const auto check=fromDaz(dst->calcLocalRotation(angles));
        if (std::min((check-reflected).length(),(check+reflected).length())<.00001f) {
            for (int k=0;k<3;++k) {
                auto *p=target[k];
                if (!editable(p) || p->getOwner()!=dst) {
                    if (!p || std::abs(p->getValue()-xyz[k])>.001) limited=true;
                } else if (!poseAngle(p,xyz[k])) limited=true;
            }
        } else if (!turnAvailable(dst,worldRotation(dst->getNodeParent())*reflected)) limited=true;
        moved=true;
    }
    return moved;
}

// Fit the finger pads to a horizontal support plane at the current wrist.
// The whole hand can then be moved to a table, a floor or another surface.
// Sample weighted skin only on demand, never in the continuous drag path.
class PalmContact {
    using Patch=std::vector<int>;
    Hand hand;
    Patch palm;
    std::array<Patch,5> pads;
    DzFigure *actor=nullptr;
    DzVertexMesh *mesh=nullptr;
    int count=0;
    const QVector3D up{0,1,0};
    bool update() {
        dzScene->update();
        actor->finalize();
        mesh=actor->getObject()->getCachedGeom();
        return mesh && mesh->getNumVertices()==count;
    }

    // The heel of the palm and the knuckle pads are not equally thick.
    // Rotate the wrist until their lower surfaces share a tangent plane.
    bool support(QVector3D forward,bool &limited) {
        const float length=forward.length();
        forward.normalize();
        const auto origin=position(hand.wrist->getWSPos());
        QVector3D heel,front;
        bool backFound=false,frontFound=false;
        auto visit=[&](const Patch &patch,bool base) {
            for (int index:patch) {
                const auto p=position(mesh->getVertex(index))-origin;
                const float along=QVector3D::dotProduct(p,forward)/length;
                if (base && along>0 && along<.55f && (!backFound || p.y()<heel.y())) {
                    heel=p;
                    backFound=true;
                }
                if (along>.86f && along<1.10f && (!frontFound || p.y()<front.y())) {
                    front=p;
                    frontFound=true;
                }
            }
        };
        visit(palm,true);
        for (int i=1;i<5;i++) visit(pads[i],false);
        if (!backFound || !frontFound) return false;
        const float span=QVector3D::dotProduct(front-heel,forward);
        const float pitch=std::atan2(heel.y()-front.y(),span)*57.29578f;
        const auto correction=QQuaternion::fromAxisAndAngle(QVector3D::crossProduct(forward,up),
                                                            std::clamp(pitch,-24.f,24.f));
        if (!turnTo(hand.wrist,correction*worldRotation(hand.wrist))) limited=true;
        return true;
    }
public:
    bool align(const Chain &chain,int side,bool &limited) {
        QVector3D normal,front;
        if (!hand.bind(chain,side) || !hand.frame(normal,front)) return false;
        actor=qobject_cast<DzFigure*>(hand.wrist->getSkeleton());
        if (!actor || !actor->getSkinBinding() || !actor->getObject()) return false;
        auto *geom=actor->getObject()->getCachedGeom();
        if (!geom || (count=geom->getNumVertices())<1) return false;
        SkinRegion base(actor,geom);
        base.add(hand.wrist,26214); // 40% or greater skin influence.
        palm=base.vertices();
        for (int i=0;i<5;i++) {
            SkinRegion digit(actor,geom);
            for (auto &b:hand.digits[i]) digit.add(b,26214);
            pads[i]=digit.vertices();
        }
        if (palm.empty() || pads[1].empty() || pads[4].empty()) return false;
        EndTurn turn;
        if (!turn.begin(chain,true) || !turn.apply(QQuaternion::rotationTo(normal,up))) return false;
        if (!update() || !hand.frame(normal,front) || !support(front,limited)) return false;

        // Straighten each phalanx in its own plane without closing the fan.
        for (auto &row:hand.digits) {
            for (int j=0;j<3 && row[j];++j) {
                if (!hasTurnAxis(row[j])) continue;
                const auto dir=Hand::direction(row,j);
                auto flat=dir;
                flat.setY(0);
                if (flat.length()<.1f*dir.length() || QVector3D::dotProduct(flat,front)<0)
                    flat=front;
                if (!turnAvailable(row[j],QQuaternion::rotationTo(dir,flat)*worldRotation(row[j]))) limited=true;
            }
        }
        for (int pass=0;pass<3;++pass) {
            if (!update()) return false;
            float plane=std::numeric_limits<float>::infinity();
            for (int j:palm) plane=std::min(plane,mesh->getVertex(j)[1]);
            if (!std::isfinite(plane)) return false;
            bool changed=false;
            for (int i=0;i<5;i++) {
                const auto &row=hand.digits[i];
                if (!hasTurnAxis(row[0]) || pads[i].empty()) continue;
                const auto base=position(row[0]->getWSPos());
                QVector3D dir;
                for (int j=0;j<3 && row[j];++j) dir+=Hand::direction(row,j);
                dir.setY(0);
                const float span=dir.length();
                if (span<.01f) continue;
                dir/=span;
                float pitch=-180;
                for (int n:pads[i]) {
                    const auto p=position(mesh->getVertex(n));
                    const float lever=QVector3D::dotProduct(p-base,dir);
                    if (lever<span*.25f) continue;
                    pitch=std::max(pitch,std::atan2(plane-p.y(),lever)*57.29578f);
                }
                if (pitch<=-179 || std::abs(pitch)<.15f) continue;
                const auto q=QQuaternion::fromAxisAndAngle(QVector3D::crossProduct(dir,up),
                                                           std::clamp(pitch,-25.f,25.f));
                if (!turnAvailable(row[0],q*worldRotation(row[0]))) limited=true;
                changed=true;
            }
            if (!changed) break;
        }
        return true;
    }
};

} // namespace direct
