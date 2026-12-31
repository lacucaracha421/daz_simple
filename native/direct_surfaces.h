#pragma once
#include "direct_dforce.h"
#include "direct_rig.h"
#include "dzfacetmesh.h"
#include <QVector3D>
#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace direct {

// A support query is vertical, in world centimetres. Broad-phase boxes are
// only for rejection: an armrest, seat and back can belong to the same mesh.
struct Support {
    float rise=-std::numeric_limits<float>::infinity();
    QVector3D point;
    bool prop=false;
    void consider(QVector3D p,float height,bool object) {
        const float dy=height-p.y();
        if (dy<=rise) return;
        rise=dy;
        point={p.x(),height,p.z()};
        prop=object;
    }
};

class SurfaceScene {
    using V=QVector3D;
    struct Bounds {
        float x0,x1,z0,z1,top;
        explicit Bounds(V p) : x0(p.x()),x1(x0),z0(p.z()),z1(z0),top(p.y()) {}
        void include(const Bounds &b) {
            x0=std::min(x0,b.x0); x1=std::max(x1,b.x1);
            z0=std::min(z0,b.z0); z1=std::max(z1,b.z1);
            top=std::max(top,b.top);
        }
        bool possible(V p,float rise) const {
            return p.x()>=x0 && p.x()<=x1 && p.z()>=z0 && p.z()<=z1 && top-p.y()>rise;
        }
    };
    struct Triangle {
        Bounds box;
        V a,du,dv;
        float inverse;
        Triangle(V a,V b,V c,float ny) : box(a),a(a),du(b-a),dv(c-a),inverse(1.f/ny) {
            box.include(Bounds(b)); box.include(Bounds(c));
        }
        void test(V p,V previous,Support &best) const {
            if (!box.possible(p,best.rise)) return;
            const float x=p.x()-a.x(),z=p.z()-a.z();
            const float u=(z*dv.x()-x*dv.z())*inverse;
            const float v=(x*du.z()-z*du.x())*inverse;
            if (u<-.00001f || v<-.00001f || u+v>1.00001f) return;
            const float y=a.y()+u*du.y()+v*dv.y();
            if (y>previous.y()+.05f && y>p.y()+.15f) {
                // Ignore overhead surfaces. Along a rounded bevel a neighbour
                // can lift this point within 1.5 mm of the next facet even if
                // that facet's tangent plane misses the previous contact.
                const auto d=previous-a;
                const float before=a.y()+((d.z()*dv.x()-d.x()*dv.z())*du.y()
                                         +(d.x()*du.z()-d.z()*du.x())*dv.y())*inverse;
                if (before>previous.y()+.05f || y>previous.y()+2.f) return;
            }
            best.consider(p,y,true);
        }
    };
    struct Branch {
        Bounds box;
        int begin,end,left=-1,right=-1;
    };
    std::vector<Triangle> triangles;
    std::vector<Branch> tree;
    float highest=0; // The floor is always a candidate.

    void add(V a,V b,V c) {
        if (std::max({a.y(),b.y(),c.y()})<=0) return;
        const auto normal=V::crossProduct(b-a,c-a);
        // Ignore walls, undersides and degenerate facets.
        if (!(normal.y()>1.e-7f && normal.y()*normal.y()>.04f*normal.lengthSquared())) return;
        triangles.emplace_back(a,b,c,normal.y());
    }
    void cache(DzNode *node) {
        node->finalize();
        auto *mesh=qobject_cast<DzFacetMesh*>(node->getObject()->getCachedGeom());
        if (!mesh) return;
        const auto *vertices=mesh->getVerticesPtr();
        const auto *faces=mesh->getFacetsPtr();
        if (!vertices || !faces) return;
        const int n=mesh->getNumVertices();
        auto point=[&](int i) { return V(vertices[i][0],vertices[i][1],vertices[i][2]); };
        for (int i=0,count=mesh->getNumFacets();i<count;++i) {
            if (mesh->isFacetHidden(i)) continue;
            const auto &f=faces[i];
            const auto &v=f.m_vertIdx;
            if (v[0]<0 || v[0]>=n || v[1]<0 || v[1]>=n || v[2]<0 || v[2]>=n) continue;
            const auto a=point(v[0]),c=point(v[2]);
            add(a,point(v[1]),c);
            if (f.isQuad() && v[3]>=0 && v[3]<n) add(a,c,point(v[3]));
        }
    }
    int split(int first,int end) {
        auto box=triangles[first].box;
        for (int i=first+1;i<end;++i) box.include(triangles[i].box);
        const int index=int(tree.size());
        tree.push_back({box,first,end});
        if (end-first>8) {
            const bool x=box.x1-box.x0>box.z1-box.z0;
            const auto middle=[&](const Bounds &b){ return x?b.x0+b.x1:b.z0+b.z1; };
            const int mid=first+(end-first)/2;
            std::nth_element(triangles.begin()+first,triangles.begin()+mid,triangles.begin()+end,
                [&](const Triangle &a,const Triangle &b){ return middle(a.box)<middle(b.box); });
            const int left=split(first,mid),right=split(mid,end);
            tree[index].left=left;
            tree[index].right=right;
        }
        return index;
    }
    void query(int index,V p,V previous,Support &best) const {
        const auto &b=tree[index];
        if (!b.box.possible(p,best.rise)) return;
        if (b.left<0) {
            for (int i=b.begin;i<b.end;++i) triangles[i].test(p,previous,best);
        } else {
            query(b.left,p,previous,best);
            query(b.right,p,previous,best);
        }
    }
public:
    void build(DzSkeleton *actor) {
        for (int i=0;i<dzScene->getNumNodes();++i) {
            auto *node=dzScene->getNode(i);
            if (!node || !node->isVisible() || !node->isVisibleInViewport()
                || !node->getObject() || node->inherits("DzBone")) continue;
            // Do not treat an actor, a fitted follower, or a rigid child of
            // either as furniture. A rigged prop can still be a valid support.
            bool attached=false;
            for (auto *p=node;p;p=p->getNodeParent()) {
                auto *s=qobject_cast<DzSkeleton*>(p);
                if (p==actor || (s && (s->getFollowTarget() || rig_detail::bind(s).actor))) {
                    attached=true;
                    break;
                }
            }
            if (!attached && !dforce::type(dforce::modifier(node->getObject()))) cache(node);
        }
        if (!triangles.empty()) {
            split(0,int(triangles.size()));
            highest=tree.front().box.top;
        }
    }
    // Even the tallest prop cannot improve the current contact above
    // this band. Use the same subtraction as Bounds::possible at ties.
    bool possible(float y,const Support &best) const { return highest-y>best.rise; }
    void sample(V p,V previous,Support &best) const {
        best.consider(p,0,false);
        if (!tree.empty()) query(0,p,previous,best);
    }
};

} // namespace direct
