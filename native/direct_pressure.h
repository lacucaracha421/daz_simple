#pragma once
#include <QVector3D>
#include <algorithm>
#include <array>
#include <cmath>
#include <execution>
#include <vector>

namespace direct::pressure {

using V=QVector3D;
inline float dot(V a,V b) { return V::dotProduct(a,b); }
inline V cross(V a,V b) { return V::crossProduct(a,b); }

struct Box {
    V lo,hi;
    explicit Box(V p) : lo(p),hi(p) {}
    void include(V p) {
        for (int i=0;i<3;++i) {
            lo[i]=std::min(lo[i],p[i]);
            hi[i]=std::max(hi[i],p[i]);
        }
    }
    bool contains(V p,float pad=0) const {
        for (int i=0;i<3;++i) if (p[i]<lo[i]-pad || p[i]>hi[i]+pad) return false;
        return true;
    }
    Box expanded(float pad) const {
        const V margin(pad,pad,pad);
        Box result(lo-margin);
        result.hi=hi+margin;
        return result;
    }
};

// Both the hand surface and the compact pressure kernels are local to one
// pose. Branches contain indices, never pointers into a DAZ vertex buffer.
template<class Item> class Tree {
    struct Branch {
        Box box;
        int first,end,left=-1,right=-1;
    };
    std::vector<Branch> nodes;
    std::vector<Item> items;
    int split(int first,int end) {
        const int index=int(nodes.size());
        Box box=items[first].box;
        for (int i=first+1;i<end;++i) {
            box.include(items[i].box.lo);
            box.include(items[i].box.hi);
        }
        nodes.push_back({box,first,end});
        if (end-first>8) {
            const auto span=box.hi-box.lo;
            int axis=span.x()>span.y()?0:1;
            if (span.z()>span[axis]) axis=2;
            auto center=[axis](const Item &a) { return a.box.hi[axis]+a.box.lo[axis]; };
            const int mid=(first+end)/2;
            std::nth_element(items.begin()+first,items.begin()+mid,items.begin()+end,
                             [&](const Item &a,const Item &b) { return center(a)<center(b); });
            const int left=split(first,mid),right=split(mid,end);
            nodes[index].left=left;
            nodes[index].right=right;
        }
        return index;
    }
    template<class Query> void visit(int i,Query &query) const {
        const auto &node=nodes[i];
        if (!query.intersects(node.box)) return;
        if (node.left>=0) {
            visit(node.left,query);
            visit(node.right,query);
        } else {
            for (int j=node.first;j<node.end;++j) query.test(items[j]);
        }
    }
public:
    void reserve(size_t count) { items.reserve(count); }
    void add(const Item &item) { items.push_back(item); }
    void build() {
        nodes.clear();
        if (items.empty()) return;
        nodes.reserve(items.size()/2+1);
        split(0,int(items.size()));
    }
    const Box *bounds() const { return nodes.empty()?nullptr:&nodes.front().box; }
    bool contains(V p,float pad=0) const { return !nodes.empty() && nodes[0].box.contains(p,pad); }
    template<class Query> void query(Query &q) const { if (!nodes.empty()) visit(0,q); }
};

struct Triangle {
    Box box;
    V a,u,v;
    Triangle(V a,V b,V c) : box(a),a(a),u(b-a),v(c-a) { box.include(b); box.include(c); }
};

// Intersect in both directions from the target. A sample is inside only
// between two exits. The closest point alone can be on the finger's side
// or point out of the body. Reject the open end at the wrist.
struct Crossings {
    V p,in,inv;
    float front=4.f,back=8.f; // world cm
    bool exitIn=false,exitOut=false;
    Crossings(V p,V in) : p(p),in(in) {
        for (int k=0;k<3;++k) inv[k]=std::abs(in[k])>1.e-7f?1.f/in[k]:0;
    }
    bool intersects(const Box &box) const {
        float a=-back,b=front;
        for (int k=0;k<3;++k) {
            if (!inv[k]) {
                if (p[k]<box.lo[k] || p[k]>box.hi[k]) return false;
                continue;
            }
            float lo=(box.lo[k]-p[k])*inv[k],hi=(box.hi[k]-p[k])*inv[k];
            if (lo>hi) std::swap(lo,hi);
            a=std::max(a,lo); b=std::min(b,hi);
            if (a>b) return false;
        }
        return true;
    }
    void test(const Triangle &t) {
        const V h=cross(in,t.v),s=p-t.a;
        const float det=dot(t.u,h);
        if (std::abs(det)<1.e-9f) return;
        const float u=dot(s,h)/det;
        if (u<-.00001f || u>1.00001f) return;
        const V q=cross(s,t.u);
        const float v=dot(in,q)/det;
        if (v<-.00001f || u+v>1.00001f) return;
        const float d=dot(t.v,q)/det;
        if (d>=0 && d<front) { front=d; exitIn=det<0; }
        if (d<0 && -d<back) { back=-d; exitOut=det>0; }
    }
};

struct Contact {
    Box box;
    V p,in;
    float depth,core,radius;
    int material;
    Contact(V p,V in,float d,float support,int material) :
        box(p),p(p),in(in),depth(d),core(support),material(material) {
        radius=core+std::clamp(1.05f+1.45f*depth,1.15f,3.1f);
        const V extent(radius,radius,radius);
        box.lo-=extent;
        box.hi+=extent;
    }
};

// Only continue an existing impression over a buried fingertip. An isolated
// pair of intersections on the far side of a thin sheet is not contact.
struct Neighbour {
    const Contact &sample;
    bool found=false;
    bool intersects(const Box &box) const { return !found && box.contains(sample.p,4.f); }
    void test(const Contact &other) {
        if (sample.material==other.material && (sample.p-other.p).lengthSquared()<25.f
            && dot(sample.in,other.in)>.45f) found=true;
    }
};

struct Field {
    Tree<Contact> samples;
    std::vector<Contact> buried;
    void build() {
        samples.build();
        if (buried.empty()) return;
        for (const auto &c:buried) {
            Neighbour nearContact{c};
            samples.query(nearContact);
            if (nearContact.found) samples.add(c);
        }
        buried.clear();
        samples.build();
    }
};

// A fitted waistband can have a hem and inward-facing return polygons.
// Estimate its compression axis from the body beneath those folds.
struct SkinPoint {
    Box box;
    V in;
    SkinPoint(V point,V inward) : box(point),in(inward) {}
};
struct Compression {
    V p,sum;
    bool intersects(const Box &box) const { return box.contains(p,3.5f); }
    void test(const SkinPoint &skin) {
        const float w=1.f-(p-skin.box.lo).lengthSquared()/12.25f;
        if (w>0) sum+=skin.in*(w*w);
    }
};

// Smooth the *displacement*, not the original surface. The largest local
// clearance constraint sets the depth. Averaging directions prevents sharp
// ridges along triangulation diagonals and duplicated UV seam vertices.
struct Blend {
    V p,normal,deepest;
    int material;
    float depth=0;
    bool skin,covered=false;
    Blend(V point,int material,bool body) : p(point),material(material),skin(body) {}
    bool intersects(const Box &box) const { return box.contains(p,covered?4.f:0.f); }
    void test(const Contact &c) {
        if (!covered && c.material!=material) return;
        const V offset=p-c.p;
        float d2=offset.lengthSquared(),needed=c.depth;
        if (covered) {
            const float behind=dot(offset,c.in);
            if (behind<-.12f || behind>4.f) return;
            d2=std::max(0.f,d2-behind*behind);
            // Keep more of the original clearance below multiple layers
            // of cloth. Fade out in depth as well as across the contact rim.
            const float gap=std::max(behind,0.f);
            needed+=std::min(skin?.16f:.10f,c.depth*.3f)-(skin?.32f:.55f)*gap;
            const float fade=std::max(0.f,(gap-2.5f)/1.5f);
            needed*=(1-fade)*(1-fade)*(1+2*fade);
            if (needed<=0) return;
        }
        if (d2>=c.radius*c.radius) return;
        const float t=std::max(0.f,std::sqrt(d2)-c.core)/(c.radius-c.core);
        const float w=(1-t)*(1-t)*(1+2*t);
        const float push=needed*w;
        if (push>depth) { depth=push; deepest=c.in; }
        normal+=c.in*(push*push);
    }
    V delta() const {
        if (depth<=0) return {};
        const V dir=normal.normalized();
        return (dot(dir,deepest)>0.f?dir:deepest)*depth;
    }
};

struct HandSurface {
    Tree<Triangle> mesh;
    Tree<SkinPoint> skin;
    struct Probe {
        V p,inward;
        float support;
        int material;
        float depth=0;
        bool buried=false;
    };
    void sample(Probe &probe,bool fitted) const {
        const V p=probe.p;
        auto &inward=probe.inward;
        if (fitted) {
            Compression direction{p};
            skin.query(direction);
            if (!direction.sum.isNull()) inward=direction.sum.normalized();
        }
        Crossings hit(p,inward);
        mesh.query(hit);
        // Coarse faces and smoothed control cages round off the bottom of
        // the impression. Scale their allowance by the interpolation span.
        const float margin=.065f+.06f*std::min(probe.support,1.f);
        if (hit.exitIn && hit.exitOut && hit.front>.0001f) {
            // A bounded margin for interpolation across the rim. Fade it
            // in on first contact; a near miss must never leave a dent.
            probe.depth=hit.front+std::min(margin,hit.front*.3f);
        } else if (!hit.exitIn && hit.front<2.5f) {
            const float skip=hit.front+.0005f;
            Crossings inside(p+inward*skip,inward);
            mesh.query(inside);
            if (inside.exitIn && inside.exitOut && inside.front+skip<4.f) {
                probe.depth=inside.front+skip+margin;
                probe.buried=true;
            }
        }
    }
    void evaluate(std::vector<Probe> &probes,bool fitted,Field &out) const {
        // Test copied points independently. Insert results in mesh order so
        // neighbour tests and floating-point accumulation remain deterministic.
        std::for_each(std::execution::par,probes.begin(),probes.end(),
                      [&](Probe &probe){ sample(probe,fitted); });
        for (const auto &q:probes) if (q.depth) {
            Contact c(q.p,q.inward,q.depth,q.support,q.material);
            if (q.buried) out.buried.push_back(c);
            else out.samples.add(c);
        }
        out.build();
    }
};

} // namespace direct::pressure
