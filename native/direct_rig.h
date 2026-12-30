#pragma once

#include "dzbone.h"
#include "dzfloatproperty.h"
#include "dzscene.h"
#include "dzskeleton.h"
#include <QHash>
#include <QPointer>
#include <QSet>
#include <QString>
#include <algorithm>
#include <array>
#include <initializer_list>
#include <vector>

namespace direct {

struct Chain {
    QPointer<DzBone> upper, lower, tip, collar;
    bool valid() const { return upper && lower && tip; }
};

struct Rig {
    QPointer<DzSkeleton> actor;
    std::array<Chain, 4> limbs{}; // Left arm, right arm, left leg, right leg.
    std::vector<QPointer<DzBone>> spine, neck; // Lowest to highest, excluding pelvis and head.
    QPointer<DzBone> head;
    std::array<QPointer<DzBone>,2> eyes{};
    QPointer<DzBone> hip;

    bool hasBody() const {
        auto live = [](const QPointer<DzBone>& bone) { return !bone.isNull(); };
        return actor && head && !spine.empty()
            && std::all_of(spine.begin(), spine.end(), live)
            && std::all_of(neck.begin(), neck.end(), live);
    }

    bool hasHip() const {
        if (!actor || !hip || !limbs[2].valid() || !limbs[3].valid()
            || actor->getFollowTarget() || hip->getFollowBone() || hip->getSkeleton() != actor.data())
            return false;
        // A world-space drag can change all three local translation channels.
        for (auto p : {hip->getXPosControl(), hip->getYPosControl(), hip->getZPosControl()}) {
            if (!p || p->getOwner() != hip.data() || p->isAlias() || p->isLocked()
                || (p->isClamped() && !(p->getMin() < p->getMax()))) return false;
        }
        return true;
    }
};

namespace rig_detail {

enum class Part { Unknown, Collar, UpperArm, Forearm, Hand, Thigh, Shin, Foot, Hip, Pelvis, Spine, Neck, Head, Eye };
struct Role {
    Part part = Part::Unknown;
    int side = 0;
};

inline Role identify(QString name) {
    // Match complete names only. A hand handle must never bind to a finger or twist.
    static const auto names = [] {
        QHash<QString, Role> table;
        auto add = [&](Part part, const char* base) {
            const QString key = QString::fromLatin1(base);
            for (int side = 0; side < 2; ++side) {
                const QString letter = side ? QStringLiteral("r") : QStringLiteral("l");
                const QString word = side ? QStringLiteral("right") : QStringLiteral("left");
                table.insert(letter + key, Role{part, side});
                table.insert(key + letter, Role{part, side});
                table.insert(word + key, Role{part, side});
                table.insert(key + word, Role{part, side});
            }
        };
        add(Part::Collar, "shoulder");
        add(Part::Collar, "collar");
        add(Part::Collar, "clavicle");
        add(Part::UpperArm, "upperarm");
        add(Part::UpperArm, "shldrbend");
        add(Part::UpperArm, "shldr");
        add(Part::Forearm, "forearm");
        add(Part::Forearm, "forearmbend");
        add(Part::Forearm, "lowerarm");
        add(Part::Hand, "hand");
        add(Part::Thigh, "thigh");
        add(Part::Thigh, "thighbend");
        add(Part::Shin, "shin");
        add(Part::Shin, "calf");
        add(Part::Foot, "foot");
        add(Part::Eye, "eye");
        add(Part::Eye, "eyeball");

        auto central = [&](Part part, std::initializer_list<const char*> keys) {
            for (auto key : keys) table.insert(QString::fromLatin1(key), Role{part, 0});
        };
        central(Part::Hip, {"hip", "hips"});
        central(Part::Pelvis, {"pelvis"});
        central(Part::Spine, {"spine", "spine1", "spine2", "spine3", "spine4",
                              "abdomen", "abdomen2", "abdomenlower", "abdomenupper",
                              "chest", "chest1", "chest2", "chestlower", "chestupper",
                              "defspine", "defspine1", "defchest", "defchest1"});
        central(Part::Neck, {"neck", "neck1", "neck2", "necklower", "neckupper"});
        central(Part::Head, {"head"});
        return table;
    }();
    name.remove('_').remove('.').remove(' ').remove('-');
    return names.value(name.toLower());
}

inline Role role(DzBone* bone) {
    Role result = identify(bone->getName());
    return result.part == Part::Unknown ? identify(bone->getLabel()) : result;
}

inline DzBone* jointParent(DzBone* child, Part part, int side) {
    for (auto node = child->getNodeParent(); node; node = node->getNodeParent()) {
        auto bone = qobject_cast<DzBone*>(node);
        if (!bone) break;
        // Genesis bend and twist channels can reside on separate bones.
        if (bone->getName().contains(QStringLiteral("twist"), Qt::CaseInsensitive)) continue;
        const Role parent = role(bone);
        return parent.part == part && parent.side == side ? bone : nullptr;
    }
    return nullptr;
}

inline void bindBody(Rig& rig, DzBone* head) {
    // Only accept a continuous head -> optional neck -> torso -> hip path.
    // Helpers and detached branches must not silently redirect body controls.
    std::vector<QPointer<DzBone>> neck, spine;
    for (auto node = head->getNodeParent(); node; node = node->getNodeParent()) {
        auto bone = qobject_cast<DzBone*>(node);
        if (!bone) return;
        const Part part = role(bone).part;
        if (part == Part::Neck && spine.empty()) {
            neck.emplace_back(bone);
        } else if (part == Part::Spine) {
            spine.emplace_back(bone);
        } else if ((part == Part::Hip || part == Part::Pelvis) && !spine.empty()) {
            rig.spine.assign(spine.rbegin(), spine.rend());
            rig.neck.assign(neck.rbegin(), neck.rend());
            rig.head = head;
            return;
        } else {
            return;
        }
    }
}

inline DzBone* hipRoot(DzBone* child) {
    DzBone* root = nullptr;
    for (auto node = child->getNodeParent(); node; node = node->getNodeParent()) {
        auto bone = qobject_cast<DzBone*>(node);
        if (!bone) break;
        const auto part = role(bone).part;
        if (part != Part::Hip && part != Part::Pelvis) continue;
        // A hip above a pelvis drives the whole figure. Never fall back to its
        // child when the hip is locked, or guess between repeated hip bones.
        if (root && !(part == Part::Hip && role(root).part == Part::Pelvis)) return nullptr;
        root = bone;
    }
    return root;
}

inline Rig bind(DzSkeleton* actor) {
    Rig result;
    std::array<int, 4> matches{};
    std::array<int, 2> eyeMatches{};
    DzBone* head = nullptr;
    int heads = 0;
    DzBoneList bones;
    actor->getAllBones(bones);
    for (auto tip : bones) {
        if (!tip) continue;
        const auto end = role(tip);
        if (end.part == Part::Head) {
            head = tip;
            ++heads;
            continue;
        }
        if (end.part == Part::Eye && !tip->getFollowBone()) {
            // Exact names only, never an eyelid, eyelash or follower target.
            if (++eyeMatches[end.side]==1) result.eyes[end.side]=tip;
            else result.eyes[end.side]=nullptr;
            continue;
        }
        const bool leg = end.part == Part::Foot;
        if (!leg && end.part != Part::Hand) continue;
        auto lower = jointParent(tip, leg ? Part::Shin : Part::Forearm, end.side);
        if (!lower) continue;
        auto upper = jointParent(lower, leg ? Part::Thigh : Part::UpperArm, end.side);
        if (!upper) continue;
        const int index = (leg ? 2 : 0) + end.side;
        // Two matching paths on one side are ambiguous, regardless of scene order.
        auto collar = leg ? nullptr : jointParent(upper, Part::Collar, end.side);
        result.limbs[index] = ++matches[index] == 1 ? Chain{upper, lower, tip, collar} : Chain{};
    }
    if (heads == 1) bindBody(result, head);
    for (auto &eye:result.eyes) {
        if (!eye) continue;
        auto *parent=eye->getNodeParent();
        while (parent && parent!=head && parent!=actor) parent=parent->getNodeParent();
        if (heads!=1 || parent!=head || eye->getSkeleton()!=actor) eye=nullptr;
        else result.head=head; // Eyes do not require a recognized spine chain.
    }
    if (result.head || std::any_of(result.limbs.begin(), result.limbs.end(),
                                   [](const Chain& limb) { return limb.valid(); }))
        result.actor = actor;
    if (result.limbs[2].valid() && result.limbs[3].valid()) {
        auto root = hipRoot(result.limbs[2].upper);
        if (root && root == hipRoot(result.limbs[3].upper)
            && (result.spine.empty() || root == hipRoot(result.spine.front())))
            result.hip = root;
    }
    return result;
}

} // namespace rig_detail

inline Rig resolveRig() {
    if (!dzScene || dzScene->isLoading()) return {};
    if (auto selected = dzScene->getPrimarySelection()) {
        auto actor = qobject_cast<DzSkeleton*>(selected);
        if (!actor) actor = selected->getSkeleton();
        QSet<DzSkeleton*> visited;
        while (actor && actor->getFollowTarget()) {
            if (visited.contains(actor)) return {};
            visited.insert(actor);
            actor = actor->getFollowTarget();
        }
        return actor ? rig_detail::bind(actor) : Rig{};
    }

    // With no selection, only one eligible independent figure may own the handles.
    Rig only;
    const int count = dzScene->getNumSkeletons();
    for (int i = 0; i < count; ++i) {
        auto actor = dzScene->getSkeleton(i);
        if (!actor || actor->getFollowTarget()) continue;
        auto candidate = rig_detail::bind(actor);
        if (!candidate.actor) continue;
        if (only.actor) return {};
        only = candidate;
    }
    return only;
}

} // namespace direct
