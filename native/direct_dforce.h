#pragma once
#include "direct_settings.h"
#include "dzapp.h"
#include "dzerrorcodes.h"
#include "dzmodifier.h"
#include "dznode.h"
#include "dzobject.h"
#include "dzscene.h"
#include "dzshape.h"
#include "dzsimulationengine.h"
#include "dzsimulationmgr.h"
#include "dzsimulationsettingsprovider.h"
#include "dzundostack.h"

namespace direct::dforce {

inline DzNumericProperty *option(DzElement *owner,const char *name) {
    return owner?qobject_cast<DzNumericProperty*>(owner->findProperty(QString::fromLatin1(name))):nullptr;
}

// Static colliders, dynamic cloth and add-ons share the very same modifier
// class. Use dForce's internal property names and enum values, never labels.
inline DzModifier *modifier(DzObject *object) {
    for (int i=0;object && i<object->getNumModifiers();++i) {
        auto *m=object->getModifier(i);
        if (m && m->inherits("DzDForceModifier")) return m;
    }
    return nullptr;
}
inline int type(DzModifier *m) {
    auto *p=option(m,"Simulation Object Type");
    return p?int(p->getDoubleValue()):0;
}
inline bool hasSurface(DzShape *shape) {
    if (!shape) return false;
    const auto names=shape->getSimulationProviderNames();
    // Some strand/hair shapes use the modifier without material providers.
    if (names.isEmpty()) return true;
    for (const auto &name:names) {
        auto *settings=shape->findSimulationSettingsProvider(name);
        if (!settings || !settings->inherits("DzDForceSettingsProvider")) continue;
        auto *visible=option(settings,"Visible in Simulation");
        auto *strength=option(settings,"Dynamics Strength");
        if ((!visible || visible->getDoubleValue()!=0) && (!strength || strength->getDoubleValue()>0))
            return true;
    }
    return false;
}

struct Targets {
    int active=0, total=0;
    Targets() {
        for (int i=0;i<dzScene->getNumNodes();++i) {
            auto *node=dzScene->getNode(i);
            if (!node || node->inherits("DzBone")) continue;
            auto *obj=node->getObject();
            auto *m=modifier(obj);
            const int kind=type(m);
            // DynamicSurface and Volume can simulate independently. An
            // add-on without its host is not a runnable cloth or hair node.
            if (kind!=1 && kind!=3) continue;
            ++total;
            auto *frozen=option(m,"Freeze Simulation");
            if (node->isVisible() && node->isVisibleInSimulation() && !node->invisibleInSimulationByGroup()
                && (!frozen || !frozen->getDoubleValue()) && hasSurface(obj->getCurrentShape())) ++active;
        }
    }
    QString summary() const {
        return active?QStringLiteral("dForce · 현재 프레임 · 대상 %1개").arg(active):
               total?QStringLiteral("dForce 대상 비활성 · 설정 확인"):QStringLiteral("dForce 대상 없음");
    }
};

// The native manager runs synchronously and pumps its own progress / Cancel
// dialog. Keep scene time, the active engine and all temporary settings local
// to this call. dForce owns the deformation cache; the rig is never re-posed.
inline QString run(bool clear) {
    auto *mgr=dzApp->getSimulationMgr();
    auto *engine=mgr?mgr->findSimulationEngine(QStringLiteral("DzDForceEngine")):nullptr;
    if (!engine) return QStringLiteral("dForce 플러그인 확인");
    if (mgr->isSimulating()) return QStringLiteral("시뮬레이션 진행 중");
    const Targets targets;
    if (!(clear?targets.total:targets.active)) return targets.summary();

    DzUndoStackLock lock;
    auto *previous=mgr->getActiveSimulationEngine();
    if (previous!=engine) mgr->setActiveSimulationEngine(engine);
    const auto time=dzScene->getTime();
    NumericOverrides options;
    QString message;
    if (mgr->getActiveSimulationEngine()!=engine) message=QStringLiteral("dForce 엔진 확인");
    else if (!clear) {
        DzElement *settings=nullptr;
        for (auto *e:mgr->getSimulationElementObjects())
            if (e && e->inherits("DzDForceEngineSettings")) { settings=e; break; }
        auto *settle=option(settings,"Stabilization Time");
        if (!settle || !options.set(settings,"Frames To Simulate",0) // Current Frame
            || !options.set(settings,"Start Bones From Memorized Pose",0)
            || (settle->getDoubleValue()<=0 && !options.set(settings,"Stabilization Time",1)))
            message=QStringLiteral("dForce 설정 잠금 확인");
    }
    if (message.isEmpty()) {
        bool succeeded=true;
        auto finished=QObject::connect(mgr,&DzSimulationMgr::simulationFinished,mgr,
                                       [&](bool ok){ succeeded=ok; });
        const DzError result=clear?mgr->clearSimulation():mgr->simulate();
        QObject::disconnect(finished);
        if (result==DZ_USER_CANCELLED_OPERATION) message=QStringLiteral("시뮬레이션 취소");
        else if (result!=DZ_NO_ERROR || !succeeded)
            message=clear?QStringLiteral("초기화 실패 · DAZ 로그 확인"):QStringLiteral("실행 중단 · DAZ 로그 확인");
        else message=clear?QStringLiteral("시뮬레이션 초기화 완료"):QStringLiteral("시뮬레이션 완료");
    }
    if (dzScene->getTime()!=time) dzScene->setTime(time);
    options.restore();
    if (previous!=engine) mgr->setActiveSimulationEngine(previous);
    dzScene->update();
    return message;
}

} // namespace direct::dforce
