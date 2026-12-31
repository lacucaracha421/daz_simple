#pragma once
#include "direct_motion.h"
#include "dzmorph.h"
#include "dzobject.h"
#include <optional>

namespace direct {

// Bind only the figure's input channels. Head aliases, left/right correctives
// and the mouth, lash and brow followers are driven by DAZ.
class Expressions {
public:
    enum Part { Smile, Jaw, Blink, Brows, Count };
    using Values=std::array<std::optional<float>,Count>;

private:
    struct Channel {
        QPointer<DzFloatProperty> property;
        double travel=1.;

        double span() const {
            auto *p=property.data();
            if (!editable(p) || p->isHidden() || !p->getOwner()) return 0;
            const double start=p->getDefaultValue();
            if (!std::isfinite(start) || !std::isfinite(p->getRawValue())
                || (p->isClamped() && start<p->getMin())) return 0;
            return p->isClamped()?std::min(travel,p->getMax()-start):travel;
        }
        std::optional<float> value() const {
            const double range=span();
            if (range<=0) return {};
            return float(std::clamp((property->getRawValue()-property->getDefaultValue())/range,0.,1.));
        }
        bool apply(double unit) const {
            const double range=span();
            if (range<=0) return false;
            // Writing the evaluated value would bake ERC into the user's key.
            const float key=float(property->getDefaultValue()+range*std::clamp(unit,0.,1.));
            if (float(property->getRawValue())!=key) property->setValue(key);
            return true;
        }
    };
    std::array<Channel,Count> channels{};

    static Channel input(DzElement *owner,DzFloatProperty *p,double travel=1.) {
        if (!p || p->getOwner()!=owner || p->isAlias()) return {};
        return {p,travel};
    }
    static Channel jawHinge(const Rig &rig) {
        // A converted figure may have a skinned lower jaw but no FACS
        // morph. Require a forward-facing hinge directly under this head.
        auto *jaw=rig.actor->findBone(QStringLiteral("lowerjaw"));
        if (!jaw || !rig.head || jaw->getNodeParent()!=rig.head || jaw->getSkeleton()!=rig.actor
            || jaw->getFollowBone() || jaw->getPointAtTarget()) return {};
        auto *p=jaw->getXRotControl();
        if (!p || p->hasControllers()) return {};
        const auto dir=(position(jaw->getEndPoint())-position(jaw->getOrigin())).normalized();
        const auto turn=fromDaz(jaw->calcLocalRotation(DzVec3(.1f,0,0)));
        if (dir.z()<.5f || turn.rotatedVector(dir).y()>=dir.y()) return {};
        return input(jaw,p,12.);
    }
public:
    void bind(const Rig &rig) {
        channels={};
        auto *actor=rig.actor.data();
        if (!actor || actor->getFollowTarget()) return;
        auto *object=actor->getObject();
        auto facs=[&](const QString &name) {
            if (auto *p=actor->findProperty(name))
                return input(actor,qobject_cast<DzFloatProperty*>(p));
            auto *m=object?qobject_cast<DzMorph*>(object->findModifier(name)):nullptr;
            return m?input(m,m->getValueControl()):Channel{};
        };
        channels[Smile]=facs(QStringLiteral("facs_ctrl_MouthSmile"));
        channels[Jaw]=facs(QStringLiteral("facs_bs_JawOpen"));
        channels[Blink]=facs(QStringLiteral("facs_ctrl_EyeBlink"));
        channels[Brows]=facs(QStringLiteral("facs_ctrl_BrowUp"));
        // Never bypass a locked FACS input by writing its driven jaw instead.
        if (!channels[Jaw].property) channels[Jaw]=jawHinge(rig);
    }
    Values values() const {
        Values result;
        for (int i=0;i<Count;++i) result[i]=channels[i].value();
        return result;
    }
    bool apply(int part,double unit) const { return channels[part].apply(unit); }
    bool reset() const {
        bool changed=false;
        for (const auto &c:channels) {
            if (c.span()<=0 || c.property->getRawValue()==c.property->getDefaultValue()) continue;
            changed|=c.apply(0);
        }
        return changed;
    }
};

} // namespace direct
