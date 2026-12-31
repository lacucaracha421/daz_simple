#pragma once
#include "direct_contact.h"
#include "direct_surfaces.h"

namespace direct {

// A single mouse gesture owns all triangle and vertex snapshots. No DAZ mesh
// buffer survives a scene evaluation. Attachments are excluded from obstacles;
// skinned followers (e.g. shoes) contribute to the moving contact patch.
class SurfaceSnap {
    using V=QVector3D;
    struct Patch {
        QPointer<DzSkeleton> actor;
        int count=0;
        std::vector<int> indices;
        std::vector<V> previous,current;
        std::vector<float> startY;

        bool read(DzVertexMesh *mesh,std::vector<V> &out,const SurfaceScene &scene,Support *best=nullptr) const {
            if (!mesh || mesh->getNumVertices()!=count) return false;
            const auto *data=mesh->getVerticesPtr();
            if (!data) return false;
            out.resize(indices.empty()?count:indices.size());
            for (size_t i=0;i<out.size();++i) {
                const auto &v=data[indices.empty()?i:indices[i]];
                out[i]=V(v[0],v[1],v[2]);
                if (!best || !scene.possible(v[1],*best)) continue;
                // A wheel step can bring an already lowered limb over a seat.
                auto approach=previous[i];
                approach.setY(std::max(approach.y(),startY[i]));
                scene.sample(out[i],approach,*best);
            }
            return true;
        }
    };
    std::vector<Patch> patches;
    SurfaceScene scene;
    QPointer<DzBone> handle;
    V origin,previous,accepted,ascent;
    QQuaternion rotation;
    bool whole=false,limb=false,freeEnd=false,resting=false;
    static constexpr float tolerance=.005f; // 0.05 mm above support, in DAZ cm
    static constexpr float gap=.004f; // Leave headroom for skin and floating-point error.

    static DzBone *corresponding(DzSkeleton *actor,DzBone *bone) {
        if (!bone || bone->getSkeleton()==actor) return bone;
        DzBoneList joints;
        actor->getAllBones(joints);
        for (auto *b:joints) if (b && b->getFollowBone()==bone) return b;
        return actor->findBone(bone->getName());
    }
    void include(DzSkeleton *actor,const Rig &rig,unsigned pins) {
        if (!actor || !actor->getObject() || !actor->isVisible() || !actor->isVisibleInViewport()) return;
        actor->finalize();
        auto *mesh=actor->getObject()->getCachedGeom();
        if (!mesh || mesh->getNumVertices()<1) return;
        Patch patch;
        patch.actor=actor;
        patch.count=mesh->getNumVertices();
        if (!whole && (limb || pins)) {
            auto *figure=qobject_cast<DzFigure*>(actor);
            if (!figure || !figure->getSkinBinding()) return;
            SkinRegion region(figure,mesh);
            auto add=[&](DzBone *b) {
                includeBranch(region,figure->getSkinBinding(),corresponding(actor,b));
            };
            if (limb) {
                add(handle);
                patch.indices=region.vertices();
            } else {
                // A planted shoe must not prevent the pelvis from lowering.
                // Its world anchor remains the responsibility of PinnedPose.
                for (int i=0;i<4;++i) {
                    if (pins & (1u<<i)) add(rig.limbs[i].tip);
                    if (pins & (0x10u<<i)) add(rig.limbs[i].lower);
                }
                const auto fixed=region.vertices();
                auto next=fixed.begin();
                for (int i=0;i<patch.count;++i) {
                    if (next!=fixed.end() && i==*next) ++next;
                    else patch.indices.push_back(i);
                }
            }
            if (patch.indices.empty()) return;
        }
        if (!patch.read(mesh,patch.previous,scene)) return;
        if (!whole) {
            patch.current.resize(patch.previous.size());
            patch.startY.reserve(patch.previous.size());
            for (const auto &v:patch.previous) patch.startY.push_back(v.y());
        }
        patches.push_back(std::move(patch));
    }

    // Exact for rigid translation. For a limb this is a cheap first estimate
    // before solving the moving shoulder, changing wrist angle and skin blend.
    Support predict(V target,const QQuaternion *turn=nullptr) const {
        Support result;
        const V from=whole?previous-origin:V(),offset=target-previous;
        for (const auto &patch:patches) for (size_t i=0;i<patch.previous.size();++i) {
            const auto p=patch.previous[i]+from;
            const auto next=turn?target+turn->rotatedVector(p-previous):p+offset;
            if (!scene.possible(next.y(),result)) continue;
            auto approach=p;
            approach.setY(std::max(p.y(),whole?patch.previous[i].y():patch.startY[i]));
            scene.sample(next,approach,result);
        }
        return result;
    }
    bool measure(Support &result) {
        for (auto &patch:patches) {
            if (!patch.actor || !patch.actor->getObject()) return false;
            patch.actor->finalize();
            if (!patch.read(patch.actor->getObject()->getCachedGeom(),patch.current,scene,&result)) return false;
        }
        return std::isfinite(result.rise);
    }
    static float correction(float y,float rise,float priorY,float priorRise) {
        float step=rise+gap;
        if (priorRise!=0 && (priorRise-rise)*(y-priorY)>0)
            step*=std::clamp((y-priorY)/(priorRise-rise),.25f,4.f);
        return step;
    }

    // A free wrist turns as the arm bends. Estimate that rotation using
    // the bones alone before paying for a full scene update. Actual skin
    // and any followers still decide whether to accept the resulting pose.
    template<class Pose>
    void predictTurn(V &target,float minimum,Pose pose) const {
        float priorY=0,priorRise=0;
        for (int pass=0;pass<3;++pass) {
            if (!pose(target) || !handle) break;
            const auto turn=worldRotation(handle)*rotation.conjugated();
            const auto hit=predict(position(handle->getWSPos()),&turn);
            if (!std::isfinite(hit.rise) || (hit.rise<=0 && hit.rise>=-tolerance)) break;
            const float y=target.y();
            const float next=std::max(minimum,y+correction(y,hit.rise,priorY,priorRise));
            if (next==y) break;
            priorY=y;
            priorRise=hit.rise;
            target.setY(next);
        }
    }
public:
    Support contact;
    bool snapped=false;

    bool begin(const Rig &rig,int id,bool figure,unsigned pins) {
        whole=figure;
        limb=id<4;
        handle=limb?rig.limbs[id].tip:rig.hip;
        freeEnd=limb && !(pins&(1u<<id));
        if (freeEnd) rotation=worldRotation(handle);
        origin=previous=accepted=position(handle->getWSPos());
        include(rig.actor,rig,pins);
        for (int i=0;i<rig.actor->getNumFollowSkeletons();++i)
            include(rig.actor->getFollowSkeleton(i),rig,pins);
        if (patches.empty()) return false;
        scene.build(rig.actor);
        if (!whole && !limb) {
            contact=predict(origin);
            snapped=contact.rise>=-tolerance && contact.rise<=0;
        }
        return true;
    }

    // Each trial uses the existing constrained pose solver and stays inside
    // the original drag's undo hold. A failed trial must never be committed.
    template<class Evaluate,class Pose>
    bool move(V requested,Evaluate evaluate,bool &reached,Pose pose) {
        // Further downward input at a settled contact cannot change the
        // pose. Any lateral or upward travel rechecks the actual surface.
        if (resting && requested.y()<=accepted.y() && requested.x()==accepted.x()
            && requested.z()==accepted.z()) {
            for (const auto &patch:patches) {
                auto *obj=patch.actor?patch.actor->getObject():nullptr;
                auto *mesh=obj?obj->getCachedGeom():nullptr;
                if (!mesh || mesh->getNumVertices()!=patch.count) return false;
            }
            reached=true;
            return true;
        }
        const bool onSupport=snapped;
        resting=false;
        snapped=false;
        V target=requested;
        if (whole || limb) {
            contact=predict(target);
            if (!std::isfinite(contact.rise)) return false;
            if (contact.rise>0) target.setY(target.y()+contact.rise+gap);
            if (whole) {
                if (!evaluate(target,reached)) return false;
                previous=position(handle->getWSPos());
                snapped=reached && contact.rise>=-tolerance;
                return true;
            }
            if (freeEnd && contact.rise>0) predictTurn(target,requested.y(),pose);
        } else if (onSupport && requested.y()<accepted.y()) {
            // A pinned calf can lift the pelvis as it crosses a bevel.
            // Predict at most one more rise in the same horizontal direction.
            V along=ascent;
            along.setY(0);
            const float distance2=along.lengthSquared();
            const float fraction=distance2>0
                ?std::clamp(V::dotProduct(requested-accepted,along)/distance2,0.f,1.f):0.f;
            target.setY(accepted.y()+ascent.y()*fraction);
        }

        float priorY=0,priorRise=0;
        bool reduced=false;
        float low=requested.y(),high=std::numeric_limits<float>::infinity();
        constexpr int attempts=7;
        for (int pass=0;pass<attempts;++pass) {
            if (!evaluate(target,reached)) return false;
            Support hit;
            if (!measure(hit)) return false;
            const float y=target.y();
            if (hit.rise<=0 && (hit.rise>=-tolerance || y<=requested.y() || pass==attempts-1)) {
                contact=hit;
                snapped=hit.rise>=-tolerance;
                if (reduced) reached=false;
                previous=position(handle->getWSPos());
                if (freeEnd) rotation=worldRotation(handle);
                resting=snapped && reached;
                ascent=!limb && onSupport && resting && target.y()>accepted.y()?target-accepted:V();
                accepted=target;
                for (auto &patch:patches) patch.current.swap(patch.previous);
                return true;
            }
            if (!limb && priorRise>0 && hit.rise>=priorRise*.9f && y>priorY && !std::isfinite(high)) {
                // A pinned ankle can make the calf move further into the
                // edge as the hip rises. Back off lateral travel instead of
                // repeatedly lifting the torso or breaking the anchor.
                auto back=previous-target;
                back.setY(0);
                const float length=back.length();
                if (length<.01f) break;
                target+=back*std::min(1.f,std::max(.1f,hit.rise*1.5f)/length);
                target.setY(priorY);
                priorRise=0;
                low=requested.y();
                reduced=true;
                continue;
            }
            if (hit.rise>0) low=y;
            else high=y;
            // The visible contact point need not move 1:1 with the joint.
            // Estimate its response, and retain a non-penetrating upper bound.
            const float step=correction(y,hit.rise,priorY,priorRise);
            float next=std::max(requested.y(),y+step);
            if (std::isfinite(high) && (next>=high || next<low)) next=(low+high)*.5f;
            if (pass==attempts-2 && std::isfinite(high)) next=high;
            priorY=y;
            priorRise=hit.rise;
            target.setY(next);
        }
        // The requested X/Z may be unreachable with a pinned elbow or a
        // joint at its stop. Stay at the last accepted point, never unpin.
        if (!evaluate(accepted,reached)) return false;
        reached=false;
        return true;
    }
};

} // namespace direct
