#pragma once

#include "dzfacetmesh.h"
#include "dzfigure.h"
#include "dzobject.h"
#include "dzshape.h"
#include "dzskinbinding.h"
#include <vector>

namespace direct {

// Skin weights address control vertices. A subdivided viewport mesh carries
// its source polygon on every child facet. Never guess a vertex stride, edit
// the figure's resolution, or use an unposed copy for contact measurements.
class SkinRegion {
    DzSkinBinding *skin;
    DzFacetMesh *cage=nullptr, *surface=nullptr;
    std::vector<unsigned char> selected;
public:
    SkinRegion(DzFigure *actor,DzVertexMesh *mesh) : skin(actor->getSkinBinding()) {
        auto *shape=actor->getObject()->getCurrentShape();
        auto *base=shape?shape->getGeometry():nullptr;
        if (!base || !mesh || !skin || base->getNumVertices()<1) return;
        if (base->getNumVertices()!=mesh->getNumVertices()) {
            cage=qobject_cast<DzFacetMesh*>(base);
            surface=qobject_cast<DzFacetMesh*>(mesh);
            if (!cage || !surface || surface->getCurrentSubDivisionLevel()<1
                || mesh->getNumVertices()<base->getNumVertices()) return;
        }
        selected.resize(base->getNumVertices());
    }

    void add(DzNode *bone,unsigned short threshold) {
        if (!bone || selected.empty()) return;
        auto *binding=skin->findBoneBinding(bone);
        auto *map=binding?binding->getWeights():nullptr;
        if (!map || map->getNumWeights()!=int(selected.size())) return;
        const auto *data=map->getWeights();
        if (!data) return;
        for (size_t i=0;i<selected.size();++i)
            if (data[i]>=threshold) selected[i]=1;
    }

    std::vector<int> vertices() const {
        std::vector<int> indices;
        if (selected.empty()) return indices;
        const auto gather=[&](const std::vector<unsigned char> &mask) {
            for (size_t i=0;i<mask.size();++i) if (mask[i]) indices.push_back(int(i));
        };
        if (!surface) {
            gather(selected);
            return indices;
        }

        // Use faces whose majority belongs to this patch. Keep adjacent
        // fingers separate even if they nearly touch in world space.
        const auto *source=cage->getFacetsPtr(), *child=surface->getFacetsPtr();
        if (!source || !child) return indices;
        std::vector<unsigned char> faces(cage->getNumFacets()), mask(surface->getNumVertices());
        for (int i=0;i<int(faces.size());++i) {
            int inside=0;
            for (int v:source[i].m_vertIdx)
                if (v>=0 && v<int(selected.size()) && selected[v]) ++inside;
            faces[i]=inside>=(source[i].isQuad()?3:2);
        }
        for (int i=0,n=surface->getNumFacets();i<n;++i) {
            const int f=child[i].m_cageIdx;
            if (f<0 || f>=int(faces.size()) || !faces[f]) continue;
            for (int v:child[i].m_vertIdx)
                if (v>=0 && v<int(mask.size())) mask[v]=1;
        }
        gather(mask);
        return indices;
    }
};

} // namespace direct
