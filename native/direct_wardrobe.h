#pragma once

#include "dzboolproperty.h"
#include "dzerrorcodes.h"
#include "dzfacegroup.h"
#include "dzfacetmesh.h"
#include "dzobject.h"
#include "dzpresentation.h"
#include "dzscene.h"
#include "dzshape.h"
#include "dzskeleton.h"
#include "dzundostack.h"
#include "dzwsmodifier.h"
#include <QPointer>
#include <QRegularExpression>
#include <QSet>
#include <QVector>
#include <algorithm>
#include <memory>

namespace direct::wardrobe {

// A fit relationship matters, even when the garment is invisible or not
// parented to its wearer. Genesis also fits its eyes, mouth, lashes and hair.
inline bool fitted(DzSkeleton *actor,DzSkeleton *item) {
    if (!actor || !item || item->getFollowTarget()!=actor || !item->isInScene() || !item->getObject())
        return false;
    const auto *p=item->getPresentation();
    const auto type=p?p->getType():QString();
    if (type.startsWith("Follower/Wardrobe",Qt::CaseInsensitive)
        || type.startsWith("Follower/Accessory",Qt::CaseInsensitive)) return true;
    static const QRegularExpression anatomy(
        "anatom|hair|lash|brow|eye|tear|mouth|teeth|tooth|tongue|gums|beard|moustache|mustache|"
        "nail|skin|genital|geograft|whisker|scalp|얼굴|눈썹|눈동자|머리카락",
        QRegularExpression::CaseInsensitiveOption);
    return !type.contains(anatomy) && !item->getName().contains(anatomy) && !item->getLabel().contains(anatomy);
}

// A merged mesh needs positive clothing evidence. Never treat all the
// unrecognized surfaces of a character as garments.
inline bool clothing(const QString &name) {
    static const QRegularExpression wordBoundary("(?<=[a-z])(?=[A-Z])");
    static const QRegularExpression garment(
        "(?:^|[^a-z])(?:cloth(?:es|ing)?|outfit|costume|shirt|tshirt|blouse|top|jacket|coat|"
        "vest|hoodie|sweater|dress|skirt|pants|trousers|shorts|jeans|leggings|underwear|bra|"
        "panties|bikini|swimsuit|socks?|stockings?|shoes?|boots?|sneakers?|heels?|gloves?|"
        "belt|scarf|hat|cap|necklace|watch|bracelet|earrings?|accessor(?:y|ies))(?:$|[^a-z])|"
        "의상|상의|하의|셔츠|재킷|바지|신발|목걸이|팔찌",
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression protectedPart(
        "skin|face|head|eyes?|iris|sclera|cornea|lash|brow|hair|mouth|teeth|nail|tongue|"
        "gums|lips|scalp|beard|genital|피부|얼굴|머리|눈썹|손톱|발톱",
        QRegularExpression::CaseInsensitiveOption);
    return !name.contains(protectedPart) && QString(name).replace(wordBoundary," ").contains(garment);
}

enum Zone { Follower=-1, Top=-2, Pants=-3, Shoes=-4, Watch=-5, Necklace=-6 };
struct Item {
    QString label;
    int zone; // Nonnegative values are ordinary material group indices.
    QPointer<DzSkeleton> follower;
    bool shown;
    bool missingSkin=false;
    bool incomplete() const { return !shown && missingSkin; }
    bool operator==(const Item &other) const {
        return label==other.label && zone==other.zone && follower==other.follower && shown==other.shown
            && missingSkin==other.missingSkin;
    }
};
using Items=QVector<Item>;

inline DzFacetMesh *geometry(DzSkeleton *actor) {
    auto *obj=actor?actor->getObject():nullptr;
    auto *shape=obj?obj->getCurrentShape():nullptr;
    return shape?qobject_cast<DzFacetMesh*>(shape->getGeometry()):nullptr;
}

// The converter preserves source object order. The trouser patches separate
// two runs of the same cloth material. Shoes and watch share another material,
// but only the watch is bound to the left forearm. No posed-coordinate cuts.
struct Tasha {
    DzMaterialFaceGroup *cloth,*patch,*accessories,*necklace;
    DzMaterialFaceGroup *genitals,*body,*legs;
    int forearm=-1;
    explicit Tasha(DzFacetMesh *mesh) :
        cloth(mesh->findMaterialGroup("Tasha_MI_NC003_Cloth01_02")),
        patch(mesh->findMaterialGroup("Tasha_MI_NC001_Patch01")),
        accessories(mesh->findMaterialGroup("Tasha_MI_NC003_Acce01_01")),
        necklace(mesh->findMaterialGroup("Tasha_MI_NC003_Acce01_01_001")),
        genitals(mesh->findMaterialGroup("Tasha_Genitals")),
        body(mesh->findMaterialGroup("Tasha_Body")),
        legs(mesh->findMaterialGroup("Tasha_Legs")) {
        if (accessories) mesh->findFaceGroup("l_forearm",&forearm);
    }
    bool matches() const {
        return cloth && patch && accessories && necklace && forearm>=0 && patch->count() && cloth->count()
            && cloth->getIndex(0)<patch->getIndex(0) && cloth->getMaxIndex()>patch->getMaxIndex();
    }
    bool complete() const { return genitals && genitals->count()>0; }
    int zone(DzFaceGroup *group,const DzFacet &face,int index) const {
        if (group==cloth) return index<patch->getIndex(0)?Pants:Top;
        if (group==patch) return Pants;
        if (group==accessories) return face.m_faceGroupIdx==forearm?Watch:Shoes;
        return Necklace;
    }
};

struct Mask {
    QSet<int> zones;
    DzFaceGroupPtr faces=new DzFaceGroup;
    int vertices,facets,topology;
    Mask(DzFacetMesh *mesh,const QSet<int> &hidden) : zones(hidden),
        vertices(mesh->getNumVertices()),facets(mesh->getNumFacets()),topology(mesh->getActiveTopologySet()) {
        const Tasha t(mesh);
        const bool split=t.matches();
        const auto *data=mesh->getFacetsPtr();
        if (split && t.complete() && !zones.contains(Pants)) {
            // Classify once on the source cage in DAZ rest-space centimeters.
            // The waistband opening, lower legs and feet stay intact in every pose.
            faces->addIndices(t.genitals);
            const auto *points=mesh->getVerticesPtr();
            auto cover=[&](DzMaterialFaceGroup *group,auto inside) {
                if (!group || !data || !points) return;
                for (int j=0;j<group->count();++j) {
                    const int f=group->getIndex(j);
                    if (f<0 || f>=facets) continue;
                    const auto &face=data[f];
                    const int size=face.isQuad()?4:3;
                    float y=0;
                    int k=0;
                    for (;k<size;++k) {
                        const int v=face.m_vertIdx[k];
                        if (v<0 || v>=vertices) break;
                        y+=points[v][1];
                    }
                    if (k==size && inside(y/size)) faces->addIndex(f);
                }
            };
            cover(t.body,[](float y){return y<92.24f;});
            cover(t.legs,[](float y){return y>67.24f;});
        }
        for (int i=0;i<mesh->getNumMaterialGroups();++i) {
            auto *group=mesh->getMaterialGroup(i);
            if (!group || !data) continue;
            if (zones.contains(i)) { faces->addIndices(group); continue; }
            if (!split || (group!=t.cloth && group!=t.patch && group!=t.accessories && group!=t.necklace))
                continue;
            for (int j=0;j<group->count();++j) {
                const int f=group->getIndex(j);
                if (f>=0 && f<facets && zones.contains(t.zone(group,data[f],f))) faces->addIndex(f);
            }
        }
    }
};
using Snapshot=std::shared_ptr<const Mask>;

// DAZ shares the base and working geometry between copies of a figure.
// Hide only on this node's freshly evaluated cage, before subdivision.
// Removing the mask leaves all original visibility flags and shaders intact.
class Layer final : public DzWSModifier {
public:
    QPointer<DzSkeleton> actor;
    QPointer<DzFacetMesh> source;
    Snapshot mask;
    Layer(DzSkeleton *owner,DzFacetMesh *mesh,const Snapshot &state) : actor(owner),source(mesh),mask(state) {
        setName(QStringLiteral("DirectPoseWardrobe"));
    }
    DzError apply(DzVertexMesh &geom,DzNode &node) override {
        if (actor!=&node || !source || source==&geom) return DZ_NO_ERROR;
        const auto state=std::atomic_load(&mask);
        auto *mesh=qobject_cast<DzFacetMesh*>(&geom);
        if (state && mesh && mesh->getNumVertices()==state->vertices && mesh->getNumFacets()==state->facets
            && mesh->getActiveTopologySet()==state->topology && geometry(actor)==source)
            mesh->hideFacets(state->faces);
        return DZ_NO_ERROR;
    }
    DzError applyInverse(DzVertexMesh &,DzNode &) override { return DZ_NO_ERROR; }
};

class Wardrobe final : public QObject {
    QVector<QPointer<Layer>> layers;
    bool enabled=true;
    Layer *find(DzSkeleton *actor,DzFacetMesh *source) const {
        for (const auto &layer:layers)
            if (layer && layer->actor==actor && layer->source==source) return layer.data();
        return nullptr;
    }
    bool set(DzSkeleton *actor,DzFacetMesh *source,const Snapshot &state) {
        if (!enabled || !actor || !source || !dzScene || !actor->isInScene() || geometry(actor)!=source)
            return false;
        DzUndoStackLock lock;
        auto *layer=find(actor,source);
        if (!state) {
            if (layer && dzScene->removeWSModifier(layer)!=DZ_NO_ERROR) return false;
            layers.removeIf([layer](const auto &p){return !p || p.data()==layer;});
        } else {
            if (layer) std::atomic_store(&layer->mask,state);
            else {
                DzTSharedPointer<Layer> added=new Layer(actor,source,state);
                if (dzScene->addWSModifier(added)!=DZ_NO_ERROR) return false;
                layers.push_back(added.data());
            }
        }
        actor->getObject()->invalidateCache();
        return true;
    }
    struct Edit final : DzUndoItem {
        QPointer<Wardrobe> owner;
        QPointer<DzSkeleton> actor;
        QPointer<DzFacetMesh> mesh;
        Snapshot before,after;
        Edit(Wardrobe *w,DzSkeleton *a,DzFacetMesh *m,Snapshot from,Snapshot to)
            : owner(w),actor(a),mesh(m),before(from),after(to) {}
        void undo() override { if (owner) owner->set(actor,mesh,before); }
        void redo() override { if (owner) owner->set(actor,mesh,after); }
    };
public:
    void setEnabled(bool value) {
        enabled=value;
        if (!enabled) clear();
    }
    void syncScene() {
        if (!enabled || !dzScene || dzScene->isLoading() || dzScene->isClearing() || dzUndoStack->isInUndoRedo())
            return;
        // Selection does not determine which figures participate in a render.
        // set() locks the undo stack for each new per-actor modifier.
        for (int i=0;i<dzScene->getNumSkeletons();++i) {
            auto *actor=dzScene->getSkeleton(i);
            auto *mesh=geometry(actor);
            if (!mesh || find(actor,mesh)) continue;
            const Tasha t(mesh);
            if (t.matches() && t.complete())
                set(actor,mesh,std::make_shared<Mask>(mesh,QSet<int>{}));
        }
    }
    void clear(bool expiredOnly=false) {
        if (layers.isEmpty()) return;
        DzUndoStackLock lock;
        layers.removeIf([expiredOnly](const auto &layer) {
            if (!layer || !dzScene) return true;
            // A deleted node may still belong to the DAZ undo stack.
            if (expiredOnly && layer->actor && layer->source) return false;
            auto actor=layer->actor;
            dzScene->removeWSModifier(layer);
            if (actor && actor->isInScene() && actor->getObject()) actor->getObject()->invalidateCache();
            return true;
        });
    }
    Items items(DzSkeleton *actor) const {
        Items result;
        if (!actor) return result;
        for (int i=0;i<actor->getNumFollowSkeletons();++i) {
            auto *f=actor->getFollowSkeleton(i);
            if (fitted(actor,f))
                result.push_back({f->getLabel().isEmpty()?f->getName():f->getLabel(),Follower,f,f->isVisible()});
        }
        auto *mesh=geometry(actor);
        if (!mesh) return result;
        auto *layer=find(actor,mesh);
        const auto state=layer?std::atomic_load(&layer->mask):Snapshot{};
        auto add=[&](QString label,int zone,bool missingSkin=false) {
            result.push_back({label,zone,nullptr,!state || !state->zones.contains(zone),missingSkin});
        };
        const Tasha t(mesh);
        if (t.matches()) {
            add(QStringLiteral("상의"),Top);
            const bool legacy=!t.complete();
            add(legacy?QStringLiteral("하의 · 골반과 허벅지 없음"):QStringLiteral("하의"),Pants,legacy);
            add(legacy?QStringLiteral("신발 · 발목 아래 없음"):QStringLiteral("신발"),Shoes,legacy);
            add(QStringLiteral("손목시계"),Watch);
            add(QStringLiteral("목걸이"),Necklace);
        } else {
            for (int i=0;i<mesh->getNumMaterialGroups();++i) {
                auto *g=mesh->getMaterialGroup(i);
                if (g && g->count() && clothing(g->getName())) add(g->getName(),i);
            }
        }
        return result;
    }
    bool toggle(DzSkeleton *actor,const Items &displayed,int index) {
        if (!actor || displayed.isEmpty() || index>=displayed.size() || displayed!=items(actor)) return false;
        const bool show=index<0?std::any_of(displayed.begin(),displayed.end(),[](const Item &i){return !i.shown;})
                               :!displayed[index].shown;
        auto *mesh=geometry(actor);
        auto *layer=find(actor,mesh);
        const auto before=layer?std::atomic_load(&layer->mask):Snapshot{};
        auto zones=before?before->zones:QSet<int>{};
        QVector<QPointer<DzSkeleton>> followers;
        for (int i=0;i<displayed.size();++i) {
            const auto &item=displayed[i];
            if ((index>=0 && i!=index) || item.shown==show) continue;
            if (item.zone==Follower) {
                auto *control=item.follower->getVisibilityControl();
                if (!control || control->isLocked()) return false;
                followers.push_back(item.follower);
            } else if (show) zones.remove(item.zone);
            else zones.insert(item.zone);
        }
        DzUndoStackHold action;
        if (!dzUndoStack->canPushItems()) { action.cancel(); return false; }
        for (const auto &item:followers) {
            if (item) item->setVisible(show);
            if (!item || item->isVisible()!=show) { action.cancel(); return false; }
        }
        if (before?before->zones!=zones:!zones.isEmpty()) {
            Snapshot after=std::make_shared<Mask>(mesh,zones);
            if (!after->faces->count()) after.reset();
            if ((!after && !zones.isEmpty()) || !set(actor,mesh,after)) {
                action.cancel();
                return false;
            }
            if (!dzUndoStack->push(new Edit(this,actor,mesh,before,after))) {
                set(actor,mesh,before);
                action.cancel();
                return false;
            }
        }
        action.accept(QStringLiteral("의상 표시 전환"));
        return true;
    }
};

} // namespace direct::wardrobe
