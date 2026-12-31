#pragma once

#include "direct_motion.h"
#include "dzapp.h"
#include "dzundostack.h"
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QUuid>
#include <QVector>
#include <limits>

namespace direct::poses {

inline QDir directory() {
    return QDir(dzApp->instanceName()=="TashaPoseSDKLab"
        ?QStringLiteral("V:/tools/daz-quick/test/native-poses/direct")
        :QStringLiteral("V:/tools/daz-quick/poses/direct"));
}

// The display label never supplies a path. Keep the identity of the row the
// user actually saw, even if another window adds or removes files.
struct Entry {
    QString file,label,timestamp;
    bool matches(const QJsonObject &data) const {
        return data.value("timestamp").toString()==timestamp && data.value("label").toString()==label;
    }
};

inline QJsonObject read(const QString &path) {
    QFile file(path);
    if (QFileInfo(path).isSymLink() || !file.open(QIODevice::ReadOnly)) return {};
    const auto data=QJsonDocument::fromJson(file.readAll()).object();
    if (data.value("version").toDouble()!=1 || data.value("label").toString().isEmpty()
        || data.value("actor").toString().isEmpty() || data.value("timestamp").toString().isEmpty()
        || data.value("bones").toObject().isEmpty()) return {};
    return data;
}

inline QVector<Entry> entries() {
    QVector<Entry> result;
    const auto dir=directory();
    const auto files=dir.entryList({"Direct-*.json"},QDir::Files|QDir::NoSymLinks,QDir::Name|QDir::Reversed);
    for (const auto &file:files) {
        const auto data=read(dir.filePath(file));
        if (!data.isEmpty()) result.push_back({file,data.value("label").toString(),data.value("timestamp").toString()});
    }
    return result;
}

inline bool remove(const Entry &entry) {
    const auto path=directory().filePath(entry.file);
    return entry.matches(read(path)) && QFile::remove(path);
}

using Bones=QHash<QString,DzBone*>;
inline Bones joints(DzSkeleton *actor) {
    Bones result;
    auto add=[&](DzBone *bone) {
        const auto name=bone->getName();
        // Do not guess between two bones with the same internal name.
        result.insert(name,result.contains(name)?nullptr:bone);
    };
    std::array<bool,2> eyes{};
    for (auto *bone:actor->getAllBones()) {
        if (!bone || bone->getSkeleton()!=actor || bone->getFollowBone()) continue;
        add(bone);
        const auto role=rig_detail::role(bone);
        if (role.part==rig_detail::Part::Eye) eyes[role.side]=true;
    }
    // Genesis 9 drives its eye attachment from the base figure. Only look
    // for independent eye joints on a follower when the base lacks them.
    if (eyes[0] && eyes[1]) return result;
    for (int i=0;i<actor->getNumFollowSkeletons();++i) {
        auto *follow=actor->getFollowSkeleton(i);
        if (!follow || follow->getFollowTarget()!=actor || !follow->isInScene()) continue;
        for (auto *bone:follow->getAllBones()) {
            if (!bone || bone->getSkeleton()!=follow || bone->getFollowBone()) continue;
            const auto role=rig_detail::role(bone);
            if (role.part==rig_detail::Part::Eye && !eyes[role.side]) add(bone);
        }
    }
    return result;
}

inline std::array<DzFloatProperty*,6> channels(DzNode *node) {
    return {node->getXRotControl(),node->getYRotControl(),node->getZRotControl(),
            node->getXPosControl(),node->getYPosControl(),node->getZPosControl()};
}

inline QJsonArray snapshot(DzNode *node) {
    QJsonArray values;
    for (auto *p:channels(node)) {
        if (!p) return {};
        const double key=p->getRawValue();
        if (!std::isfinite(key)) return {};
        values.append(key);
    }
    return values;
}

inline bool save(DzSkeleton *actor,Entry &entry) {
    const auto root=snapshot(actor);
    const auto nodes=joints(actor);
    if (root.isEmpty() || nodes.isEmpty()) return false;
    QJsonObject bones;
    for (auto it=nodes.cbegin();it!=nodes.cend();++it) {
        if (!it.value() || it.key().isEmpty()) return false;
        const auto values=snapshot(it.value());
        if (values.isEmpty()) return false;
        bones.insert(it.key(),values);
    }
    const auto now=QDateTime::currentDateTime();
    const auto name=actor->getLabel().isEmpty()?actor->getName():actor->getLabel();
    const auto label=name+QStringLiteral(" · ")+now.toString("MM.dd HH:mm:ss");
    const auto utc=now.toUTC();
    const auto timestamp=utc.toString(Qt::ISODateWithMs);
    const QJsonObject data{{"version",1},{"timestamp",timestamp},
                           {"actor",name},{"label",label},{"root",root},{"bones",bones}};
    const auto bytes=QJsonDocument(data).toJson(QJsonDocument::Compact);
    const auto dir=directory();
    if (!dir.mkpath(".")) return false;
    const auto file=QStringLiteral("Direct-")+utc.toString("yyyyMMdd-HHmmss-zzz")+"-"
        +QUuid::createUuid().toString(QUuid::Id128)+".json";
    QSaveFile out(dir.filePath(file));
    if (!out.open(QIODevice::WriteOnly) || out.write(bytes)!=bytes.size() || !out.commit()) return false;
    entry={file,label,timestamp};
    return true;
}

inline bool valid(const QJsonArray &values) {
    if (values.size()!=6) return false;
    for (const auto &value:values)
        if (!value.isDouble() || !std::isfinite(value.toDouble())
            || std::abs(value.toDouble())>std::numeric_limits<float>::max()) return false;
    return true;
}

inline QString load(DzSkeleton *actor,const Entry &entry,bool &changed) {
    changed=false;
    const auto data=read(directory().filePath(entry.file));
    const auto root=data.value("root").toArray();
    const auto bones=data.value("bones").toObject();
    const auto invalid=QStringLiteral("포즈 파일 확인");
    if (!valid(root) || !entry.matches(data)) return invalid;
    const auto nodes=joints(actor);
    int matches=0;
    for (auto it=bones.begin();it!=bones.end();++it) {
        if (it.key().isEmpty() || !valid(it.value().toArray())) return invalid;
        if (nodes.value(it.key())) ++matches;
    }
    if (!matches) return QStringLiteral("일치하는 관절 없음");

    const bool sameRig=matches==bones.size() && matches==nodes.size();
    bool partial=!sameRig;
    DzUndoStackHold action;
    if (!dzUndoStack->canPushItems()) {
        action.cancel();
        return QStringLiteral("실행 취소 기록 확인");
    }
    auto apply=[&](DzNode *node,const QJsonArray &values) {
        int axis=0;
        for (auto *p:channels(node)) {
            const float key=float(values.at(axis++).toDouble());
            if (!p || p->getOwner()!=node) { partial=true; continue; }
            const auto before=p->getRawValue();
            if (before==key) continue;
            if (!editable(p)) { partial=true; continue; }
            // setValue takes a key, not the angle after ERC evaluation.
            p->setValue(p->isClamped()?float(std::clamp(double(key),p->getMin(),p->getMax())):key);
            const auto after=p->getRawValue();
            if (after!=before) changed=true;
            if (after!=key) partial=true;
        }
    };
    if (sameRig) apply(actor,root);
    for (auto it=bones.begin();it!=bones.end();++it)
        if (auto *bone=nodes.value(it.key())) apply(bone,it.value().toArray());
    if (changed) action.accept(QStringLiteral("직접 포즈 불러오기"));
    else action.cancel();
    if (partial) return changed?QStringLiteral("포즈 일부 적용 · 골격과 잠금 확인")
                               :QStringLiteral("적용할 변경 없음 · 골격과 잠금 확인");
    return QStringLiteral("포즈 불러오기 완료");
}

} // namespace direct::poses
