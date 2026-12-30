#pragma once
#include "direct_motion.h"
#include "direct_render.h"
#include "dzbackdrop.h"
#include "dzboolproperty.h"
#include "dzbox3.h"
#include "dzclassfactory.h"
#include "dzcustomdata.h"
#include "dzenumproperty.h"
#include "dzspotlight.h"
#include "dzviewportmgr.h"

namespace direct {

enum class Lighting { Scene, Soft, Rim, Daylight };

inline bool irayView(Dz3DViewport *view) {
    auto *style=view?view->getDrawStyle():nullptr;
    return style && style->inherits("DzIrayDrawStyle");
}

inline bool switchPreview(Dz3DViewport *view) {
    const bool enable=!irayView(view);
    const char *target=enable?"DzIrayDrawStyle":"DzTexturedStyle";
    for (int i=0;i<DzViewportMgr::getNumUserDrawStyles();++i) {
        auto *style=DzViewportMgr::getUserDrawStyle(i);
        if (!style || !style->inherits(target)) continue;
        DzUndoStackLock lock;
        return view->setUserDrawStyle(style->getDescription()) && irayView(view)==enable;
    }
    return false;
}

class Studio {
    // The name is for the Scene pane only. Removal requires both an original
    // object reference and our DAZ data item, never a label or name prefix.
    static constexpr auto tag="DAZQuick.DirectPose.Studio";
    using Light=DzTSharedPointer<DzSpotLight>;
    std::vector<QPointer<DzSpotLight>> lights;
    QPointer<DzNode> addedEnvironment;
    DzTSharedPointer<DzBackdrop> original,backdrop;
    NumericOverrides environment;

    struct Lamp {
        const char *role;
        float x,y,z,width,height,lumens,kelvin;
    };
    struct Stage {
        QVector3D aim,right,front;
        float scale=1;
        Stage(DzCamera *camera,DzSkeleton *actor) {
            aim=position(camera->getFocalPoint());
            if (actor) {
                const auto box=actor->getWSBoundingBox();
                const auto extent=position(box.getMax()-box.getMin());
                const float span=std::max({extent.x(),extent.y(),extent.z()});
                if (span>0 && std::isfinite(span)) {
                    aim=position(box.getCenter());
                    aim.setY(aim.y()+extent.y()*.14f);
                    scale=std::clamp(span/166.f,.2f,8.f);
                }
            }
            front=worldRotation(camera).rotatedVector({0,0,1});
            front.setY(0);
            if (front.lengthSquared()<.0001f) front={0,0,1};
            front.normalize();
            right=QVector3D::crossProduct({0,1,0},front);
        }
        Light create(const Lamp &s) const {
            Light lamp=new DzSpotLight;
            const auto name=QStringLiteral("DirectPoseStudio_")+s.role;
            lamp->setName(dzScene->getUniqueTopLevelName(name));
            lamp->setLabel(dzScene->getUniqueTopLevelLabel(QStringLiteral("Direct Pose · ")+s.role));
            lamp->addDataItem(new DzSimpleElementData(tag));
            lamp->setSelectable(false);
            lamp->setDisplayPersistence(false);
            lamp->setShowEdge(false);
            const auto eye=aim+(right*s.x+QVector3D(0,s.y,0)+front*s.z)*scale;
            lamp->setWSPos(DzVec3(eye.x(),eye.y(),eye.z()));
            lamp->aimAt(DzVec3(aim.x(),aim.y(),aim.z()));
            lamp->getPhotometricModeControl()->setBoolValue(true);
            lamp->getLightGeometryControl()->setValue(DzDistantLight::Rectangle);
            lamp->getLightWidthControl()->setValue(s.width*scale);
            lamp->getLightHeightControl()->setValue(s.height*scale);
            lamp->getLightFluxControl()->setValue(s.lumens*scale*scale);
            lamp->getLightTemperatureControl()->setValue(s.kelvin);
            lamp->getRenderEmitterControl()->setBoolValue(false);
            lamp->setSpreadAngle(100);
            return lamp;
        }
    };
    static bool ours(DzNode *node) {
        return node && node->isInScene() && node->findDataItem(tag);
    }
    static DzNode *sceneEnvironment() {
        for (int i=0;i<dzScene->getNumNodes();++i) {
            auto *node=dzScene->getNode(i);
            if (node && node->inherits("DzEnvironmentNode")) return node;
        }
        return nullptr;
    }
    DzNode *ensureEnvironment() {
        if (auto *node=sceneEnvironment()) return node;
        // The Iray plugin exposes its node via the registered class factory.
        // A fresh DAZ 6 scene has no environment until the first Iray preview.
        const auto *factory=DzApp::findClassFactory("DzEnvironmentNode");
        if (!factory) return nullptr;
        DzNodePtr node=factory->createTypedInstance<DzNode>();
        if (!node) return nullptr;
        node->addDataItem(new DzSimpleElementData(tag));
        if (!node->findDataItem(tag) || !dzScene->addNode(node)) return nullptr;
        addedEnvironment=node.data();
        return node.data();
    }
    void clearLamps() {
        for (auto &light:lights) if (ours(light)) dzScene->removeNode(light);
        lights.clear();
    }
    void reset() {
        clearLamps();
        environment.restore();
        if (ours(addedEnvironment)) dzScene->removeNode(addedEnvironment);
        if (backdrop && dzScene->getBackdrop()==backdrop.data())
            dzScene->setBackdrop(original);
        forget();
    }
    void setBackdrop(QColor color,bool alpha) {
        if (!backdrop || dzScene->getBackdrop()!=backdrop.data()) {
            original=dzScene->getBackdrop();
            backdrop=new DzBackdrop;
            backdrop->addDataItem(new DzSimpleElementData(tag));
            dzScene->setBackdrop(backdrop);
        }
        backdrop->setBackgroundColor(color);
        backdrop->setVisible(!alpha);
        backdrop->setVisibleInRender(!alpha);
    }

public:
    Lighting preset=Lighting::Scene;
    bool transparent=false;

    void forget() {
        // Scene clearing owns removal. Never restore an old backdrop into a new scene.
        lights.clear();
        addedEnvironment=nullptr;
        environment.forget();
        original.clear();
        backdrop.clear();
        preset=Lighting::Scene;
        transparent=false;
    }
    QString apply(Lighting next,bool alpha,DzCamera *camera,DzSkeleton *actor,bool relight) {
        DzUndoStackLock lock;
        for (auto &light:lights)
            if (ours(light) && light->getNumNodeChildren())
                return QStringLiteral("조명 하위 항목 분리 필요");
        if (ours(addedEnvironment) && addedEnvironment->getNumNodeChildren())
            return QStringLiteral("환경 하위 항목 분리 필요");
        if (next==Lighting::Scene && !alpha) {
            reset();
            dzScene->update();
            return {};
        }
        auto *env=ensureEnvironment();
        if (!env) return QStringLiteral("Iray 환경 설정 확인");
        const bool soft=next==Lighting::Soft, rim=next==Lighting::Rim;
        const double intensity=soft?.075:rim?.025:.16;
        environment.restore();
        if (!environment.set(env,"Draw Dome",0) || !environment.set(env,"Draw Ground",!alpha)
            || (next!=Lighting::Scene && (!environment.set(env,"Environment Mode",0)
                                      || !environment.set(env,"Environment Intensity",intensity)))) {
            reset();
            return QStringLiteral("Iray 환경 설정 잠금 확인");
        }
        if (relight) {
            const Stage stage(camera,actor);
            std::vector<Light> nextLights;
            if (soft) {
                nextLights.push_back(stage.create({"Key",-143,114,175,130,125,84000,5600}));
                nextLights.push_back(stage.create({"Fill",135,49,145,110,145,34000,7100}));
            } else if (rim) {
                nextLights.push_back(stage.create({"Key",-162,82,110,68,95,66000,5000}));
                nextLights.push_back(stage.create({"Rim",85,67,-95,60,140,105000,8300}));
                nextLights.push_back(stage.create({"Fill",80,32,158,130,130,5200,7450}));
            } else if (next==Lighting::Daylight) {
                nextLights.push_back(stage.create({"Sun",-158,242,120,48,48,120000,5650}));
                nextLights.push_back(stage.create({"Sky",105,17,160,200,200,37000,8050}));
            }
            clearLamps();
            for (auto &light:nextLights) {
                if (!light->findDataItem(tag) || !dzScene->addNode(light)) {
                    reset();
                    return QStringLiteral("스튜디오 조명 생성 실패");
                }
                lights.push_back(light.data());
            }
        }
        setBackdrop(soft?QColor(199,200,201):rim?QColor(42,48,61):QColor(201,218,229),alpha);
        preset=next;
        transparent=alpha;
        dzScene->update();
        return {};
    }
};
} // namespace direct
