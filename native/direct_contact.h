#pragma once
#include "direct_hand.h"
#include "dzbox3.h"
#include <limits>

namespace direct {

// Explicit, one-shot surface tools. The optional drag constraint reuses
// the same skin regions without changing what the G shortcut does.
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

inline void includeBranch(SkinRegion &region,DzSkinBinding *skin,DzBone *tip) {
    if (!tip || !skin) return;
    for (int i=0;i<skin->getNumBoneBindings();++i) {
        auto *binding=skin->getBoneBinding(i);
        auto *bone=binding?binding->getBone():nullptr;
        auto *node=bone;
        while (node && node!=tip) node=node->getNodeParent();
        if (node) region.add(bone,13107); // At least 20% influence.
    }
}

// Determine the low point of the posed skin from the wrist or ankle down.
inline bool surfaceHeight(DzBone *tip,float &height) {
    auto figure=qobject_cast<DzFigure*>(tip->getSkeleton());
    if (!figure || !figure->getObject() || !figure->getSkinBinding()) return false;
    figure->finalize();
    auto mesh=figure->getObject()->getCachedGeom();
    auto skin=figure->getSkinBinding();
    if (!mesh || !skin || mesh->getNumVertices()<=0) return false;
    height=std::numeric_limits<float>::infinity();
    SkinRegion region(figure,mesh);
    includeBranch(region,skin,tip);
    for (int index:region.vertices())
        height=std::min(height,mesh->getVertex(index)[1]);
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
        Hand hand;
        QVector3D forward;
        if (!hand.bind(c,index) || !hand.frame(normal,forward)) return false;
    }
    if (normal.isNull()) return false;
    limited=!turn.apply(QQuaternion::rotationTo(normal,up));
    return true;
}

} // namespace direct
