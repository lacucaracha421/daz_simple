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

        bool read(DzVertexMesh *mesh,std::vector<V> &out) const {
            if (!mesh || mesh->getNumVertices()!=count) return false;
            const auto *data=mesh->getVerticesPtr();
            if (!data) return false;
            out.resize(indices.empty()?count:indices.size());
            for (size_t i=0;i<out.size();++i) {
                const auto &v=data[indices.empty()?i:indices[i]];
                out[i]=V(v[0],v[1],v[2]);
            }
            return true;
        }
    };
    std::vector<Patch> patches;
    SurfaceScene scene;
    QPointer<DzBone> handle;
    V origin,previous,accepted;
    bool whole=false,limb=false;
    static constexpr float gap=.005f; // 0.05 mm above support, in DAZ cm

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
        if (!patch.read(mesh,patch.previous)) return;
        if (!whole) {
            patch.startY.reserve(patch.previous.size());
            for (const auto &v:patch.previous) patch.startY.push_back(v.y());
        }
        patches.push_back(std::move(patch));
    }

    // Exact for rigid translation. For a limb this is a cheap first estimate
    // before solving the moving shoulder, changing wrist angle and skin blend.
    Support predict(V target) const {
        Support result;
        const V from=whole?previous-origin:V(),offset=target-previous;
        for (const auto &patch:patches) for (size_t i=0;i<patch.previous.size();++i) {
            const auto p=patch.previous[i]+from;
            auto approach=p;
            approach.setY(std::max(p.y(),whole?patch.previous[i].y():patch.startY[i]));
            scene.sample(p+offset,approach,result);
        }
        return result;
    }
    bool measure(Support &result) {
        for (auto &patch:patches) {
            if (!patch.actor || !patch.actor->getObject()) return false;
            patch.actor->finalize();
            if (!patch.read(patch.actor->getObject()->getCachedGeom(),patch.current)) return false;
            for (size_t i=0;i<patch.current.size();++i) {
                // The wheel can move a lowered limb over a seat after it
                // crossed the seat height in empty space earlier in this drag.
                auto approach=patch.previous[i];
                approach.setY(std::max(approach.y(),patch.startY[i]));
                scene.sample(patch.current[i],approach,result);
            }
        }
        return std::isfinite(result.rise);
    }
public:
    Support contact;
    bool snapped=false;

    bool begin(const Rig &rig,int id,bool figure,unsigned pins) {
        whole=figure;
        limb=id<4;
        handle=limb?rig.limbs[id].tip:rig.hip;
        origin=previous=accepted=position(handle->getWSPos());
        include(rig.actor,rig,pins);
        for (int i=0;i<rig.actor->getNumFollowSkeletons();++i)
            include(rig.actor->getFollowSkeleton(i),rig,pins);
        if (patches.empty()) return false;
        scene.build(rig.actor);
        return true;
    }

    // Each trial uses the existing constrained pose solver and stays inside
    // the original drag's undo hold. A failed trial must never be committed.
    template<class Evaluate>
    bool move(V requested,Evaluate evaluate,bool &reached) {
        snapped=false;
        V target=requested;
        if (whole || limb) {
            contact=predict(target);
            if (!std::isfinite(contact.rise)) return false;
            if (contact.rise>0) target.setY(target.y()+contact.rise+gap);
            if (whole) {
                if (!evaluate(target,reached)) return false;
                previous=position(handle->getWSPos());
                snapped=reached && contact.rise>=-gap;
                return true;
            }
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
            if (hit.rise<=0 && (hit.rise>=-.015f || y<=requested.y() || pass==attempts-1)) {
                contact=hit;
                snapped=hit.rise>=-.015f;
                if (reduced) reached=false;
                previous=position(handle->getWSPos());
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
            float step=hit.rise+gap;
            if (priorRise!=0 && (priorRise-hit.rise)*(y-priorY)>0)
                step*=std::clamp((y-priorY)/(priorRise-hit.rise),.25f,4.f);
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
