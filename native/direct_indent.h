#pragma once
#include "direct_contact.h"
#include "direct_pressure.h"
#include "dzwsmodifier.h"
#include "dzundostack.h"
#include "dzerrorcodes.h"
#include "dzpresentation.h"
#include <QElapsedTimer>
#include <QScopedValueRollback>
#include <memory>

namespace direct::pressure {

using Parts=std::vector<QPointer<DzFigure>>;
using Mask=std::vector<unsigned char>;
struct Regions {
    Mask blocked;
    std::vector<unsigned short> material;
};

inline Parts targets(const Rig &rig) {
    auto *actor=qobject_cast<DzFigure*>(rig.actor.data());
    auto visible=[](DzFigure *f) {
        return f && f->isInScene() && f->getObject() && f->isVisible() && f->isVisibleInViewport()
            && !f->invisibleByGroup() && !f->invisibleInViewportByGroup();
    };
    if (!visible(actor) || !actor->getSkinBinding() || (!rig.limbs[0].valid() && !rig.limbs[1].valid()))
        return {};
    Parts parts={actor};
    for (int i=0;i<actor->getNumFollowSkeletons();++i) {
        auto *f=qobject_cast<DzFigure*>(actor->getFollowSkeleton(i));
        if (!visible(f) || f->getFollowTarget()!=actor) continue;
        // Eyes, mouth, lashes and hair are followers too. Imported wardrobe
        // can lack presentation metadata; require an actual fit relationship.
        const auto *p=f->getPresentation();
        if (p && !p->getType().isEmpty() && !p->getType().startsWith("Follower/Wardrobe")
            && p->getType()!="Follower") continue;
        parts.push_back(f);
    }
    return parts;
}

// Bits 0/1 identify the two hands. Bits 2/3 protect each hand's own
// forearm, including twist bones, blended cuff vertices and the wrist seam.
// The opposite bare arm remains a valid contact target.
inline Regions regions(const Rig &rig,DzFigure *part,DzFacetMesh *mesh) {
    const int count=mesh->getNumVertices();
    Regions result;
    result.material.resize(count);
    const auto *faces=mesh->getFacetsPtr();
    for (int i=0,n=mesh->getNumFacets();faces && i<n;++i)
        for (int v:faces[i].m_vertIdx) if (v>=0 && v<count) result.material[v]=faces[i].m_materialIdx;
    auto &mask=result.blocked;
    mask.resize(count);
    auto *skin=part->getSkinBinding();
    if (!skin) return result;
    for (int side=0;side<2;++side) {
        const Chain &chain=rig.limbs[side];
        if (!chain.valid()) continue;
        SkinRegion hand(part,mesh),arm(part,mesh);
        for (int i=0;i<skin->getNumBoneBindings();++i) {
            auto *binding=skin->getBoneBinding(i);
            auto *bone=binding?qobject_cast<DzBone*>(binding->getBone()):nullptr;
            if (!bone) continue;
            DzNode *source=bone;
            if (part!=rig.actor)
                source=bone->getFollowBone()?bone->getFollowBone():rig.actor->findBone(bone->getName());
            for (auto *p=source;p && p!=rig.actor;p=p->getNodeParent()) {
                if (p==chain.tip) hand.add(bone,13107);
                if (p==chain.lower) { arm.add(bone,1311); break; }
            }
        }
        for (int i:hand.vertices()) mask[i]|=1<<side;
        for (int i:arm.vertices()) mask[i]|=4<<side;
    }
    return result;
}

struct Surface {
    DzFacetMesh *mesh;
    const DzPnt3 *points;
    const DzFacet *faces;
    int n,count;
    bool hidden;
    explicit Surface(DzFacetMesh *m) : mesh(m),points(m->getVerticesPtr()),faces(m->getFacetsPtr()),
        n(m->getNumVertices()),count(m->getNumFacets()),hidden(m->hasHiddenFacets()) {}
    V point(int i) const { return {points[i][0],points[i][1],points[i][2]}; }
    int corners(int i) const {
        const int size=faces[i].isQuad()?4:3;
        for (int j=0;j<size;++j) {
            const int v=faces[i].m_vertIdx[j];
            if (v<0 || v>=n) return 0;
        }
        return hidden && mesh->isFacetHidden(i)?0:size;
    }
    void colliders(const Mask &mask,std::array<HandSurface,2> &hands) const {
        for (int i=0;i<count;++i) {
            const auto &v=faces[i].m_vertIdx;
            if (v[0]<0 || v[0]>=n || !(mask[v[0]]&3)) continue;
            const int size=corners(i);
            if (!size) continue;
            int group=3;
            for (int j=0;j<size;++j) group&=mask[v[j]];
            if (group!=1 && group!=2) continue;
            auto &tree=hands[group-1].mesh;
            const V a=point(v[0]),c=point(v[2]);
            tree.add({a,point(v[1]),c});
            if (size==4) tree.add({a,c,point(v[3])});
        }
        for (auto &h:hands) h.mesh.build();
    }

    void sample(const Regions &region,HandSurface &hand,int side,bool fitted,Field &field) const {
        const auto &mask=region.blocked;
        const int exclude=3|(4<<side);
        Mask local(n);
        int candidates=0;
        for (int i=0;i<n;++i) {
            if (!(mask[i]&exclude) && hand.mesh.contains(point(i),4.f)) { local[i]=1; ++candidates; }
        }
        if (!candidates) return;
        std::vector<V> normal(n);
        struct Patch { int face; float length; };
        std::vector<Patch> coarse;
        for (int i=0;i<count;++i) {
            const auto &v=faces[i].m_vertIdx;
            const int size=corners(i);
            if (!size) continue;
            int active=0;
            for (int j=0;j<size;++j) active+=local[v[j]];
            if (!active) continue;
            const V a=point(v[0]),b=point(v[1]),c=point(v[2]),d=size==4?point(v[3]):a;
            const V inward=cross(d-b,c-a);
            for (int j=0;j<size;++j) normal[v[j]]+=inward;

            // On coarse garments a fingertip can cross a face without
            // enclosing a corner. Support the contact out to its cage edge.
            if (active!=size) continue;
            const float span=std::max({(a-b).lengthSquared(),(b-c).lengthSquared(),
                                       (c-d).lengthSquared(),(d-a).lengthSquared()});
            if (span>1.f) coarse.push_back({i,std::sqrt(span)});
        }
        // The subdivision stencil averages adjacent control points. Keep
        // the core wide enough to support an isolated fingertip at a seam.
        const float support=mesh->getCurrentSubDivisionLevel()>0?.75f:0.f;
        for (int i=0;i<n;++i) if (local[i]) {
            normal[i].normalize();
            if (!fitted && !normal[i].isNull()) hand.skin.add({point(i),normal[i]});
            hand.sample(point(i),normal[i],support,region.material[i],fitted,field);
        }
        // Interpolate the area-weighted directions along the actual mesh.
        // A flat normal per triangle can fold a coarse rim over its neighbour.
        for (const auto &[i,length]:coarse) {
            const auto &v=faces[i].m_vertIdx;
            const bool quad=faces[i].isQuad();
            const int last=quad?v[3]:v[0];
            const V a=point(v[0]),b=point(v[1]),c=point(v[2]),d=point(last);
            const float core=std::min(2.f,.62f*length);
            const int steps=std::min(8,int(std::ceil(length/.6f)));
            for (int x=0;x<=steps;++x) for (int y=0;y<=steps;++y) {
                if ((x==0 || x==steps) && (y==0 || y==steps)) continue;
                if (!quad && x+y>steps) continue;
                const float s=float(x)/steps,t=float(y)/steps;
                auto interpolate=[&](V a,V b,V c,V d) {
                    return quad?(a+(b-a)*s)*(1-t)+(d+(c-d)*s)*t:a+(b-a)*s+(c-a)*t;
                };
                const V dir=interpolate(normal[v[0]],normal[v[1]],normal[v[2]],normal[last]);
                hand.sample(interpolate(a,b,c,d),dir.normalized(),core,faces[i].m_materialIdx,fitted,field);
            }
        }
        if (!fitted) hand.skin.build();
        field.build();
    }
};

struct Target {
    Regions control,surface;
    std::array<Field,2> fields;
};

struct Frame {
    Parts parts;
    std::vector<Target> targets;
    bool prepare(const Rig &rig,const Parts &figures) {
        std::array<HandSurface,2> hands;
        parts=figures;
        targets.resize(parts.size());
        for (size_t i=0;i<parts.size();++i) {
            auto *part=parts[i].data();
            if (!part || !part->getObject()) return false;
            part->finalize();
            auto *obj=part->getObject();
            auto *shape=obj->getCurrentShape();
            auto *cage=shape?qobject_cast<DzFacetMesh*>(shape->getGeometry()):nullptr;
            auto *mesh=qobject_cast<DzFacetMesh*>(obj->getCachedGeom());
            if (!mesh || !cage || !mesh->getVerticesPtr() || !mesh->getFacetsPtr()) {
                if (!i) return false;
                continue;
            }
            auto &target=targets[i];
            target.control=regions(rig,part,cage);
            if (mesh->getNumVertices()!=cage->getNumVertices()) target.surface=regions(rig,part,mesh);
            const auto &mask=target.surface.blocked.empty()?target.control:target.surface;
            const Surface surface(mesh);
            if (!i) surface.colliders(mask.blocked,hands);
            for (int side=0;side<2;++side)
                surface.sample(mask,hands[side],side,i!=0,target.fields[side]);
        }
        return true;
    }
    void apply(DzVertexMesh &geom,DzNode &node) const {
        size_t part=0;
        while (part<parts.size() && parts[part]!=&node) ++part;
        if (part==parts.size()) return;
        const auto &target=targets[part];
        const int n=geom.getNumVertices();
        const auto &region=n==int(target.control.blocked.size())?target.control:target.surface;
        const auto &mask=region.blocked;
        auto *vertices=geom.getVerticesPtr();
        if (!vertices || int(mask.size())!=n) return;
        for (int i=0;i<n;++i) {
            if (mask[i]&3) continue;
            auto &v=vertices[i];
            Blend blend({v[0],v[1],v[2]},region.material[i],part==0);
            for (int side=0;side<2;++side) {
                if (mask[i]&(4<<side)) continue;
                blend.covered=false;
                target.fields[side].samples.query(blend);
                // Transfer the impression only to layers behind the garment.
                blend.covered=true;
                for (size_t j=1;j<targets.size();++j)
                    if (j!=part) targets[j].fields[side].samples.query(blend);
            }
            if (!blend.depth) continue;
            const V delta=blend.delta();
            for (int k=0;k<3;++k) v[k]+=delta[k];
        }
    }
};

// DzWSModifier receives the posed world-space control mesh before DAZ's
// final subdivision. No scene traversal, evaluation, or cache mutation in
// apply(). All colliders and samples belong to one immutable pose snapshot.
class Modifier final : public DzWSModifier {
public:
    std::shared_ptr<const Frame> frame;
    Modifier() { setName(QStringLiteral("DirectPoseBodyIndent")); }
    DzError apply(DzVertexMesh &geom,DzNode &node) override {
        if (const auto current=std::atomic_load(&frame)) current->apply(geom,node);
        return DZ_NO_ERROR;
    }
    DzError applyInverse(DzVertexMesh &,DzNode &) override { return DZ_NO_ERROR; }
};

} // namespace direct::pressure

namespace direct {

class BodyIndent {
    QPointer<pressure::Modifier> modifier;
    pressure::Parts parts;
    int undoIndex=-1;
    bool pending=false,busy=false;
    QElapsedTimer settling;
    std::vector<QMetaObject::Connection> listeners;
    int outstanding=0;

    void stopWaiting() {
        for (const auto &c:listeners) QObject::disconnect(c);
        listeners.clear();
        settling.invalidate();
        outstanding=0;
    }
    // The standard Mesh Smoothing modifier completes collision fitting
    // asynchronously. After clearing a previous impression, wait for its
    // next result without pumping events or holding the DAZ undo lock.
    void waitForClothes() {
        for (size_t j=1;j<parts.size();++j) {
            if (!parts[j] || !parts[j]->getObject()) continue;
            parts[j]->finalize();
            auto *obj=parts[j]->getObject();
            for (int i=0;i<obj->getNumModifiers();++i) {
                auto *m=obj->getModifier(i);
                if (!m || !m->inherits("DzMeshSmoothModifier")) continue;
                auto *enable=qobject_cast<DzNumericProperty*>(m->findProperty("Enable Smoothing"));
                if (enable && !enable->getDoubleValue()) continue;
                ++outstanding;
                listeners.push_back(QObject::connect(m,&DzModifier::currentValueChanged,modifier,
                    [this]{ --outstanding; },Qt::SingleShotConnection));
            }
        }
        if (outstanding) settling.start();
    }
    void invalidate() {
        for (const auto &part:parts)
            if (part && part->isInScene() && part->getObject()) part->getObject()->invalidateCache();
    }
public:
    bool waiting() const { return settling.isValid(); }
    void request() { pending=true; }
    void suspend() {
        if (modifier) std::atomic_store(&modifier->frame,std::shared_ptr<const pressure::Frame>());
        request();
    }
    void clear() {
        stopWaiting();
        if (!modifier && parts.empty()) return;
        DzUndoStackLock lock;
        if (modifier) {
            suspend();
            if (dzScene) dzScene->removeWSModifier(modifier);
            modifier.clear();
        }
        invalidate();
        parts.clear();
        pending=false;
    }
    bool sync(const Rig &rig,bool enabled) {
        if (!enabled && !modifier) return true;
        if (busy || !dzScene || dzScene->isLoading() || dzScene->isClearing() || dzUndoStack->isInUndoRedo())
            return false;
        const auto next=enabled?pressure::targets(rig):pressure::Parts{};
        const bool changed=!modifier || pending || next!=parts || undoIndex!=dzUndoStack->getCurrentIndex();
        if (enabled && modifier && !changed) {
            if (!waiting()) return true;
            // Some smoothing configurations have no deferred work.
            if (outstanding>0 && settling.elapsed()<500) return true;
        }
        QScopedValueRollback<bool> guard(busy,true);
        DzUndoStackLock lock;
        if (next.empty()) {
            if (modifier) { clear(); dzScene->update(); }
            return !enabled;
        }
        for (const auto &p:next) if (p->getObject()->isBuildingGeom()) return false;
        stopWaiting();
        if (!modifier) {
            modifier=new pressure::Modifier;
            if (dzScene->addWSModifier(modifier)!=DZ_NO_ERROR) {
                if (modifier) modifier->deleteIfNotReferenced();
                modifier.clear();
                parts.clear();
                return false;
            }
        }
        if (!modifier) return false;
        if (changed) {
            // Iray can leave a follower's unsubdivided control mesh cached.
            // Re-evaluate the unpressed viewport pose even on first enable.
            suspend();
            if (parts!=next) {
                invalidate();
                parts=next;
            }
            invalidate();
            dzScene->update();
            waitForClothes();
            undoIndex=dzUndoStack->getCurrentIndex();
            pending=false;
            if (waiting()) return true;
        }
        auto frame=std::make_shared<pressure::Frame>();
        if (!frame->prepare(rig,parts)) { clear(); return false; }
        std::atomic_store(&modifier->frame,std::shared_ptr<const pressure::Frame>(std::move(frame)));
        invalidate();
        dzScene->update();
        undoIndex=dzUndoStack->getCurrentIndex();
        pending=false;
        return true;
    }
};

} // namespace direct
