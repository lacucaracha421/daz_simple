#pragma once
#include "direct_contact.h"
#include "direct_pressure.h"
#include "dzwsmodifier.h"
#include "dzundostack.h"
#include "dzerrorcodes.h"
#include "direct_wardrobe.h"
#include "dzfacetshape.h"
#include <QElapsedTimer>
#include <QMutex>
#include <QScopedValueRollback>
#include <atomic>
#include <execution>
#include <memory>
#include <numeric>

namespace direct::pressure {

using Parts=std::vector<QPointer<DzFigure>>;
using Mask=std::vector<unsigned char>;
struct Regions {
    Mask blocked;
    std::vector<unsigned short> material;
    std::array<std::vector<int>,2> handFaces;
    std::vector<int> first,incident;

    // Build the vertex-to-face index once. Keep hidden faces in the index:
    // their visibility (unlike their connectivity) can change with a pose.
    void index(DzFacetMesh *mesh,bool hands) {
        const int n=int(blocked.size()),count=mesh->getNumFacets();
        const auto *faces=mesh->getFacetsPtr();
        first.resize(n+1);
        for (int i=0;i<count;++i) {
            const auto &v=faces[i].m_vertIdx;
            const int size=faces[i].isQuad()?4:3;
            int group=hands?3:0;
            for (int j=0;j<size;++j) {
                if (v[j]<0 || v[j]>=n) { group=0; continue; }
                group&=blocked[v[j]];
                ++first[v[j]];
            }
            if (group==1 || group==2) handFaces[group-1].push_back(i);
        }
        std::partial_sum(first.begin(),first.end(),first.begin());
        incident.resize(first.back());
        for (int i=count-1;i>=0;--i) {
            const auto &v=faces[i].m_vertIdx;
            for (int j=0,size=faces[i].isQuad()?4:3;j<size;++j)
                if (v[j]>=0 && v[j]<n) incident[--first[v[j]]]=i;
        }
    }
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
        if (!visible(f) || !wardrobe::fitted(actor,f)) continue;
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

struct Topology {
    int vertices=0,facets=0,level=0,set=0;
    Topology()=default;
    explicit Topology(const DzFacetMesh *mesh) :
        vertices(mesh->getNumVertices()),facets(mesh->getNumFacets()),
        level(mesh->getCurrentSubDivisionLevel()),set(mesh->getActiveTopologySet()) {}
    bool matches(const DzFacetMesh *mesh) const {
        return mesh && vertices==mesh->getNumVertices() && facets==mesh->getNumFacets()
            && level==mesh->getCurrentSubDivisionLevel() && set==mesh->getActiveTopologySet();
    }
};

// One entry per visible part, owned by BodyIndent on the main thread.
// Rebuilding the posed vertex buffer alone does not change the regions.
struct PartCache : QObject {
    QPointer<DzFigure> owner;
    QPointer<DzSkeleton> actor;
    QPointer<DzSkinBinding> skin;
    QPointer<DzFacetMesh> base;
    std::array<QPointer<DzBone>,4> joints;
    Topology control,surface;
    Regions cage,subdivided;
    std::vector<int> local;
    std::shared_ptr<std::atomic_bool> valid=std::make_shared<std::atomic_bool>(true);

    static auto arms(const Rig &rig) {
        std::array<QPointer<DzBone>,4> result;
        for (int side=0;side<2;++side) if (rig.limbs[side].valid()) {
            result[side*2]=rig.limbs[side].tip;
            result[side*2+1]=rig.limbs[side].lower;
        }
        return result;
    }
    PartCache(const Rig &rig,DzFigure *part,DzFacetMesh *source,DzFacetMesh *mesh) :
        owner(part),actor(rig.actor),skin(part->getSkinBinding()),base(source),joints(arms(rig)),
        control(source),surface(mesh),cage(regions(rig,part,source)) {
        if (surface.vertices!=control.vertices) subdivided=regions(rig,part,mesh);
        visible().index(mesh,part==actor);
        auto expire=[flag=valid] { flag->store(false); };
        auto *obj=part->getObject();
        connect(part,&DzSkeleton::followTargetChanged,this,expire,Qt::DirectConnection);
        connect(part,&DzFigure::graftListChanged,this,expire,Qt::DirectConnection);
        connect(obj,&DzObject::currentShapeSwitched,this,expire,Qt::DirectConnection);
        connect(obj,&DzObject::shapeTopologyChanged,this,expire,Qt::DirectConnection);
        connect(obj,&DzObject::cachedTopologyChanged,this,expire,Qt::DirectConnection);
        connect(obj,&DzObject::materialListChanged,this,expire,Qt::DirectConnection);
        connect(source,&DzVertexMesh::topologyChanged,this,expire,Qt::DirectConnection);
        connect(source,&QObject::destroyed,this,expire,Qt::DirectConnection);
        connect(obj->getCurrentShape(),&DzShape::subdivisonChanged,this,expire,Qt::DirectConnection);
        if (skin) {
            connect(skin,&QObject::destroyed,this,expire,Qt::DirectConnection);
            connect(skin,&DzSkinBinding::boneBindingListChanged,this,expire,Qt::DirectConnection);
            connect(skin,&DzSkinBinding::weightsChanged,this,expire,Qt::DirectConnection);
            connect(skin,&DzSkinBinding::weightListChanged,this,expire,Qt::DirectConnection);
        }
    }
    Regions &visible() { return subdivided.blocked.empty()?cage:subdivided; }
    bool matches(const Rig &rig,DzFigure *part,DzFacetMesh *source,DzFacetMesh *mesh) const {
        return valid->load() && owner==part && actor==rig.actor && skin==part->getSkinBinding()
            && base==source && joints==arms(rig) && control.matches(source) && surface.matches(mesh);
    }
};
using Cache=std::vector<std::unique_ptr<PartCache>>;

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
    void colliders(const Regions &region,std::array<HandSurface,2> &hands) const {
        for (int side=0;side<2;++side) {
            auto &tree=hands[side].mesh;
            tree.reserve(2*region.handFaces[side].size());
            for (int i:region.handFaces[side]) {
                const int size=corners(i);
                if (!size) continue;
                const auto &v=faces[i].m_vertIdx;
                const V a=point(v[0]),c=point(v[2]);
                tree.add({a,point(v[1]),c});
                if (size==4) tree.add({a,c,point(v[3])});
            }
        }
        std::for_each(std::execution::par,hands.begin(),hands.end(),[](HandSurface &h){h.mesh.build();});
    }

    void sample(PartCache &cache,HandSurface &hand,int side,bool fitted,bool needSkin,Field &field) const {
        if (!hand.mesh.bounds()) return;
        const Box bounds=hand.mesh.bounds()->expanded(4.f);
        const auto &region=cache.visible();
        const auto &mask=region.blocked;
        const int exclude=3|(4<<side);
        std::vector<int> candidates;
        for (int i=0;i<n;++i)
            if (!(mask[i]&exclude) && bounds.contains(point(i))) candidates.push_back(i);
        if (candidates.empty()) return;
        auto &local=cache.local;
        local.resize(n,-1);
        std::vector<V> normal(candidates.size());
        // Accumulate each adjacent face once, in the original mesh order.
        std::vector<quint64> touched((count+63)/64);
        for (int j=0;j<int(candidates.size());++j) {
            const int i=candidates[j];
            local[i]=j;
            for (int k=region.first[i];k<region.first[i+1];++k) {
                const int f=region.incident[k];
                touched[f/64]|=quint64(1)<<(f%64);
            }
        }
        struct Patch { int face; float length; };
        std::vector<Patch> coarse;
        for (int word=0;word<int(touched.size());++word) {
            for (auto bits=touched[word];bits;bits&=bits-1) {
                const int i=word*64+qCountTrailingZeroBits(bits);
                const auto &v=faces[i].m_vertIdx;
                const int size=corners(i);
                if (!size) continue;
                const V a=point(v[0]),b=point(v[1]),c=point(v[2]),d=size==4?point(v[3]):a;
                const V inward=cross(d-b,c-a);
                bool complete=true;
                for (int j=0;j<size;++j) {
                    const int index=local[v[j]];
                    if (index>=0) normal[index]+=inward;
                    else complete=false;
                }

                // On coarse garments a fingertip can cross a face without
                // enclosing a corner. Support the contact out to its cage edge.
                if (!complete) continue;
                const float span=std::max({(a-b).lengthSquared(),(b-c).lengthSquared(),
                                           (c-d).lengthSquared(),(d-a).lengthSquared()});
                if (span>1.f) coarse.push_back({i,std::sqrt(span)});
            }
        }
        // The subdivision stencil averages adjacent control points. Keep
        // the core wide enough to support an isolated fingertip at a seam.
        const float support=mesh->getCurrentSubDivisionLevel()>0?.75f:0.f;
        std::vector<HandSurface::Probe> probes;
        probes.reserve(candidates.size());
        auto add=[&](V p,V inward,float core,int material) {
            if (hand.mesh.contains(p,2.5f) && !inward.isNull())
                probes.push_back({p,inward,core,material});
        };
        if (needSkin) hand.skin.reserve(candidates.size());
        for (size_t j=0;j<candidates.size();++j) {
            const int i=candidates[j];
            normal[j].normalize();
            if (needSkin && !normal[j].isNull()) hand.skin.add({point(i),normal[j]});
            add(point(i),normal[j],support,region.material[i]);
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
                const V dir=interpolate(normal[local[v[0]]],normal[local[v[1]]],
                                        normal[local[v[2]]],normal[local[last]]);
                add(interpolate(a,b,c,d),dir.normalized(),core,faces[i].m_materialIdx);
            }
        }
        for (int i:candidates) local[i]=-1;
        if (needSkin) hand.skin.build();
        hand.evaluate(probes,fitted,field);
    }
};

// The shape's base geometry is in bind pose. For SubD, copy the posed
// world-space cage just before DAZ replaces it with the display mesh.
// Garment smoothing can deliver both a raw and a settled cage.
struct Capture {
    QMutex mutex;
    std::vector<V> first,last;
    void read(const DzVertexMesh *mesh) {
        if (!mesh || !mesh->getVerticesPtr()) return;
        QMutexLocker guard(&mutex);
        auto &points=first.empty()?first:last;
        points.resize(mesh->getNumVertices());
        const auto *data=mesh->getVerticesPtr();
        for (size_t i=0;i<points.size();++i) points[i]=V(data[i][0],data[i][1],data[i][2]);
    }
};
using Captures=std::vector<std::shared_ptr<Capture>>;

struct Target {
    struct Change { int index; V delta; };
    struct Fitted {
        int index,material,mask;
        V raw,settled,rawDelta,settledDelta;
    };
    std::shared_ptr<std::atomic_bool> valid;
    Topology control;
    std::array<Field,2> fields;
    std::vector<Change> changes;
    std::vector<Fitted> fitted;
};

struct Frame {
    Parts parts;
    std::vector<Target> targets;

    V displacement(size_t part,V p,int material,int mask) const {
        Blend blend(p,material,part==0);
        for (int side=0;side<2;++side) {
            if (mask&(4<<side)) continue;
            blend.covered=false;
            targets[part].fields[side].samples.query(blend);
            // Transfer the impression only to layers behind the garment.
            blend.covered=true;
            for (size_t j=1;j<targets.size();++j)
                if (j!=part) targets[j].fields[side].samples.query(blend);
        }
        return blend.delta();
    }

    bool bake(size_t part,const PartCache &cache,const std::shared_ptr<Capture> &capture) {
        auto &target=targets[part];
        target.valid=cache.valid;
        target.control=cache.control;
        const int count=target.control.vertices;
        std::vector<Box> bounds;
        for (size_t j=0;j<targets.size();++j) {
            if (!j && part) continue;
            for (const auto &field:targets[j].fields)
                if (auto *b=field.samples.bounds()) bounds.push_back(b->expanded(j==part?0.f:4.f));
        }
        if (bounds.empty()) return true;
        auto inRange=[&](V p) {
            for (const auto &box:bounds) if (box.contains(p)) return true;
            return false;
        };
        std::vector<V> raw,settled;
        if (capture) {
            QMutexLocker guard(&capture->mutex);
            raw.swap(capture->first);
            settled.swap(capture->last);
        }
        auto *mesh=parts[part]->getObject()->getCachedGeom();
        if (raw.empty() && (!mesh || mesh->getNumVertices()!=count || !mesh->getVerticesPtr()))
            return false;
        if ((!raw.empty() && raw.size()!=size_t(count)) ||
            (!settled.empty() && settled.size()!=size_t(count))) return false;
        const auto *data=raw.empty()?mesh->getVerticesPtr():nullptr;
        const auto &region=cache.cage;
        auto *facets=qobject_cast<DzFacetMesh*>(mesh);
        const bool hidden=target.control.matches(facets) && facets->hasHiddenFacets();
        for (int i=0;i<count;++i) {
            const int mask=region.blocked[i];
            if (mask&3) continue;
            const V p=data?V(data[i][0],data[i][1],data[i][2]):raw[i];
            const V q=settled.empty()?p:settled[i];
            if (!inRange(p) && (q==p || !inRange(q))) continue;
            // A visible garment can transfer pressure to other layers. Do
            // not transfer it to vertices belonging only to hidden faces.
            if (hidden && std::none_of(region.incident.begin()+region.first[i],
                                       region.incident.begin()+region.first[i+1],
                                       [facets](int f){return !facets->isFacetHidden(f);})) continue;
            const int material=region.material[i];
            if (part) {
                target.fitted.push_back({i,material,mask,p,q});
            } else {
                const V delta=displacement(part,p,material,mask);
                if (!delta.isNull()) target.changes.push_back({i,delta});
            }
        }
        // Each fitted point is independent. Only immutable pressure fields
        // and copied coordinates are read by the workers, never SDK objects.
        std::for_each(std::execution::par,target.fitted.begin(),target.fitted.end(),
            [&](Target::Fitted &f) {
                f.rawDelta=displacement(part,f.raw,f.material,f.mask);
                f.settledDelta=f.raw==f.settled?f.rawDelta:displacement(part,f.settled,f.material,f.mask);
            });
        return true;
    }

    bool prepare(const Rig &rig,const Parts &figures,Cache &cache,const Captures &captures) {
        std::array<HandSurface,2> hands;
        parts=figures;
        targets.resize(parts.size());
        cache.resize(parts.size());
        for (size_t i=0;i<parts.size();++i) {
            auto *part=parts[i].data();
            if (!part || !part->getObject()) return false;
            part->finalize();
            auto *obj=part->getObject();
            auto *shape=obj->getCurrentShape();
            auto *cage=shape?qobject_cast<DzFacetMesh*>(shape->getGeometry()):nullptr;
            auto *mesh=qobject_cast<DzFacetMesh*>(obj->getCachedGeom());
            if (!mesh || !cage || !mesh->getVerticesPtr() || !mesh->getFacetsPtr() || !cage->getFacetsPtr()) {
                cache[i].reset();
                if (!i) return false;
                continue;
            }
            auto &entry=cache[i];
            if (!entry || !entry->matches(rig,part,cage,mesh))
                entry=std::make_unique<PartCache>(rig,part,cage,mesh);
            const Surface surface(mesh);
            if (!i) surface.colliders(entry->visible(),hands);
            for (int side=0;side<2;++side)
                surface.sample(*entry,hands[side],side,i!=0,!i && parts.size()>1,targets[i].fields[side]);
        }
        // All layers must be sampled before transferring their pressure.
        for (size_t i=0;i<parts.size();++i)
            if (cache[i] && !bake(i,*cache[i],captures[i])) return false;
        return true;
    }

    void apply(DzVertexMesh &geom,DzNode &node) const {
        size_t part=0;
        while (part<parts.size() && parts[part]!=&node) ++part;
        if (part==parts.size()) return;
        const auto &target=targets[part];
        if (!target.valid || !target.valid->load() || !target.control.matches(qobject_cast<DzFacetMesh*>(&geom)))
            return;
        auto *vertices=geom.getVerticesPtr();
        if (!vertices) return;
        for (const auto &change:target.changes)
            for (int k=0;k<3;++k) vertices[change.index][k]+=change.delta[k];
        for (const auto &f:target.fitted) {
            auto &v=vertices[f.index];
            const V p(v[0],v[1],v[2]);
            // Collision fitting can change a few points again when the
            // underlying skin moves. Re-evaluate only those local samples.
            const V delta=p==f.raw?f.rawDelta:p==f.settled?f.settledDelta:
                displacement(part,p,f.material,f.mask);
            if (!delta.isNull()) for (int k=0;k<3;++k) v[k]+=delta[k];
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
    pressure::Cache cache;
    pressure::Captures captures;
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
    void captureCages() {
        captures.assign(parts.size(),nullptr);
        for (size_t i=0;i<parts.size();++i) {
            auto *obj=parts[i]->getObject();
            auto *shape=qobject_cast<DzFacetShape*>(obj->getCurrentShape());
            if (!i && shape && !shape->isSubDivisionActive()) continue;
            auto capture=std::make_shared<pressure::Capture>();
            captures[i]=capture;
            listeners.push_back(QObject::connect(obj,&DzObject::aboutToFinalize,modifier,
                [capture](const DzVertexMesh *mesh){capture->read(mesh);},Qt::DirectConnection));
        }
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
        cache.clear();
        captures.clear();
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
        const bool changed=!modifier || pending || next!=parts || undoIndex!=dzUndoStack->getCurrentIndex()
            || std::any_of(cache.begin(),cache.end(),[](const auto &c){return c && !c->valid->load();});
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
        if (changed) stopWaiting();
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
                cache.clear();
            }
            for (auto &entry:cache) if (entry && !entry->valid->load()) entry.reset();
            captureCages();
            invalidate();
            dzScene->update();
            waitForClothes();
            undoIndex=dzUndoStack->getCurrentIndex();
            pending=false;
            if (waiting()) return true;
        }
        auto frame=std::make_shared<pressure::Frame>();
        if (!frame->prepare(rig,parts,cache,captures)) { clear(); return false; }
        stopWaiting();
        captures.clear();
        std::atomic_store(&modifier->frame,std::shared_ptr<const pressure::Frame>(std::move(frame)));
        invalidate();
        dzScene->update();
        undoIndex=dzUndoStack->getCurrentIndex();
        pending=false;
        return true;
    }
};

} // namespace direct
