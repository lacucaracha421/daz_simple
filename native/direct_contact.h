#pragma once
#include "direct_motion.h"
#include "dzbox3.h"
#include "dzfigure.h"
#include "dzobject.h"
#include "dzskinbinding.h"
#include "dzvertexmesh.h"
#include <limits>

namespace direct {

// Explicit, one-shot surface tools. No continuous ground constraint, scene
// edits, hidden targets, or assumptions about the figure's stature.
inline bool groundFigure(const Rig &rig) {
    auto actor=rig.actor.data();
    if (!canMove(actor) || actor->getFollowTarget()) return false;
    float floor=std::numeric_limits<float>::infinity();
    auto include=[&](DzSkeleton *part) {
        if (!part || !part->getObject() || !part->isVisibleInViewport()) return;
        part->finalize();
        const auto box=part->getWSBoundingBox();
        if (box.isValid()) floor=std::min(floor,box.getMinY());
    };
    include(actor);
    for (int i=0;i<actor->getNumFollowSkeletons();++i) include(actor->getFollowSkeleton(i));
    return std::isfinite(floor) && moveTo(actor,position(actor->getWSPos())-QVector3D(0,floor,0));
}

// Use the actual evaluated skin only when vertex indices correspond to its
// weight maps. A bounding box of a bone would measure its pivot, not its sole.
inline bool surfaceHeight(DzBone *tip,float &height) {
    auto figure=qobject_cast<DzFigure*>(tip->getSkeleton());
    if (!figure || !figure->getObject() || !figure->getSkinBinding()) return false;
    figure->finalize();
    auto mesh=figure->getObject()->getCachedGeom();
    auto skin=figure->getSkinBinding();
    if (!mesh || !skin || mesh->getNumVertices()<=0) return false;
    height=std::numeric_limits<float>::infinity();
    const int count=mesh->getNumVertices();
    for (int i=0;i<skin->getNumBoneBindings();++i) {
        auto binding=skin->getBoneBinding(i);
        auto node=binding?binding->getBone():nullptr;
        while (node && node!=tip) node=node->getNodeParent();
        if (!node) continue;
        auto map=binding->getWeights();
        if (!map || map->getNumWeights()!=count) continue;
        const auto *weights=map->getWeights();
        if (!weights) continue;
        for (int j=0;j<count;++j) {
            if (weights[j]<13107) continue; // At least 20% influence from this bone.
            const auto p=mesh->getVertex(j);
            height=std::min(height,p[1]);
        }
    }
    return std::isfinite(height);
}

inline bool groundEnd(const Chain &c,bool leg,bool hingePin,bool &limited) {
    float y;
    Solver solve;
    if (!c.valid() || !canTurn(c.tip) || !surfaceHeight(c.tip,y)
        || !solve.begin(c.upper,c.lower,c.tip,leg)) return false;
    const auto rotation=worldRotation(c.tip);
    for (int pass=0;pass<3 && std::abs(y)>.015f;++pass) {
        const auto target=position(c.tip->getWSPos())-QVector3D(0,y,0);
        if (hingePin) solve.aimLower(target); else solve.apply(target,0);
        if (!turnTo(c.tip,rotation)) limited=true;
        // A new bone transform does not immediately invalidate the figure's
        // world-space cache. Evaluate the scene before measuring a second time.
        dzScene->update();
        if (!surfaceHeight(c.tip,y)) return false;
    }
    if (std::abs(y)>.05f) limited=true;
    return true;
}

// The palm normal is derived from the wrist and two knuckle landmarks.
// Use descendants so rigs with separate metacarpals work too.
inline bool levelEnd(const Chain &c,int index,bool &limited) {
    EndTurn turn;
    if (!turn.begin(c,index<2)) return false;
    const QVector3D up(0,1,0);
    QVector3D normal;
    if (index>=2) {
        // Remove tilt while retaining the shoe's heading in its bind pose.
        normal=worldRotation(c.tip).rotatedVector(up);
    } else {
        DzBone *first=nullptr,*last=nullptr;
        for (auto node:c.tip->getNodeChildren(true)) {
            auto b=qobject_cast<DzBone*>(node);
            if (!b || b->getSkeleton()!=c.tip->getSkeleton()) continue;
            auto key=b->getName().toLower().remove('_').remove('.').remove('-');
            if (key.endsWith("index1") || key.endsWith("index01")) first=b;
            if (key.endsWith("pinky1") || key.endsWith("pinky01") || key.endsWith("little1")) last=b;
        }
        if (!first || !last) return false;
        const auto wrist=position(c.tip->getWSPos());
        const auto a=position(first->getWSPos())-wrist,b=position(last->getWSPos())-wrist;
        normal=QVector3D::crossProduct(a,b).normalized()*(index==0?1.f:-1.f);
    }
    if (normal.isNull()) return false;
    limited=!turn.apply(QQuaternion::rotationTo(normal,up));
    return true;
}

} // namespace direct
