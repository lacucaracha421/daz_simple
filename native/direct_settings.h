#pragma once
#include "dznumericproperty.h"
#include "dzelement.h"
#include <QPointer>
#include <cmath>
#include <vector>

namespace direct {

// DAZ keeps these options on the engine. Restore just the non-animated
// properties we wrote, including the absence of a key on untouched defaults.
class NumericOverrides {
    struct Change {
        QPointer<DzNumericProperty> property;
        double before, applied;
        bool hadKey;
    };
    std::vector<Change> changes;
public:
    bool set(DzElement *owner,const QString &name,double value) {
        auto *p=owner?qobject_cast<DzNumericProperty*>(owner->findProperty(name)):nullptr;
        if (!p) return false;
        const double previous=p->getDoubleValue();
        if (std::abs(previous-value)<1.e-6) return true;
        if (p->isLocked() || p->hasControllers() || p->canAnimate()) return false;
        const bool hadKey=p->hasKeys();
        p->setDoubleValue(value);
        changes.push_back({p,previous,p->getDoubleValue(),hadKey});
        return std::abs(changes.back().applied-value)<1.e-5;
    }
    void restore() {
        for (auto it=changes.rbegin();it!=changes.rend();++it) {
            auto *p=it->property.data();
            if (!p || p->getDoubleValue()!=it->applied) continue;
            if (!it->hadKey && p->getNumKeys()==1) p->deleteKeys(0,0);
            if (p->getDoubleValue()!=it->before) p->setDoubleValue(it->before);
        }
        changes.clear();
    }
    void forget() { changes.clear(); }
};

} // namespace direct
