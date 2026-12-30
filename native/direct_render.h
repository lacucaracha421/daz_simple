#pragma once
#include "dzapp.h"
#include "dzrenderer.h"
#include "dzrendermgr.h"
#include "dzrenderoptions.h"
#include "dzundostack.h"
#include "dznumericproperty.h"
#include "dzelement.h"
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QImageReader>
#include <QPointer>
#include <QSize>
#include <QTemporaryDir>
#include <cmath>
#include <vector>

namespace direct {

// Iray's options live on the renderer, even when the output options are a copy.
// Keep only the properties we wrote. Don't replace intervening edits or turn an
// untouched default into a permanent key when the override ends.
class IrayOverrides {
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

inline QSize outputSize(DzRenderMgr *mgr,QSize viewport,bool high) {
    auto *opt=mgr?mgr->getRenderOptions():nullptr;
    if (opt && !opt->renderViewport() && !opt->getImageSize().isEmpty()) viewport=opt->getImageSize();
    const int side=high?2560:1280;
    return viewport.scaled(side,side,Qt::KeepAspectRatio);
}

// Render calls must run on DAZ's UI thread. The manager pumps the native
// progress/cancel UI. Lock undo only while changing and restoring our settings.
class IrayRender {
    DzRenderMgr *manager;
    QPointer<DzRenderer> previous;
    IrayOverrides options;

    bool configure(DzElement *holder,bool high) {
        return options.set(holder,"Render Mode",0) // Photoreal
            && options.set(holder,"Min Samples",high?32:5)
            && options.set(holder,"Max Samples",high?2048:64)
            && options.set(holder,"Max Time",high?1200:90)
            && options.set(holder,"Rendering Quality Enable",high)
            && (!high || (options.set(holder,"Rendering Quality",1.5)
                       && options.set(holder,"Rendering Converged Ratio",.985)))
            && options.set(holder,"Post Denoiser Available",1)
            && options.set(holder,"Post Denoiser Enable",1)
            && options.set(holder,"Post Denoiser Start Iteration",high?32:8);
    }
public:
    explicit IrayRender(DzRenderMgr *mgr) : manager(mgr) {}
    ~IrayRender() {
        DzUndoStackLock lock;
        options.restore();
        if (previous && manager->getActiveRenderer()!=previous)
            manager->setActiveRenderer(previous);
    }
    QString save(QSize size,bool high,bool transparent,QString &name) {
        auto *iray=manager->findRenderer("DzIrayRenderer");
        if (!iray) return QStringLiteral("NVIDIA Iray 플러그인 확인");
        if (manager->isRendering() || iray->isRendering()) return QStringLiteral("다른 렌더 진행 중");
        QDir dir(QStringLiteral("V:/tools/daz-quick/renders"));
        if (!dir.mkpath(".")) return QStringLiteral("renders 폴더 생성 실패");
        // DAZ can write an unfinished frame even when doRender returns false.
        // Publish only the completed PNG, on the same volume, without overwrite.
        QTemporaryDir staging(dir.filePath(".direct-pose-XXXXXX"));
        if (!staging.isValid()) return QStringLiteral("renders 폴더 쓰기 권한 확인");
        name=QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss-zzz")+".png";
        const QString path=staging.filePath(name);

        DzRenderOptions local;
        {
            DzUndoStackLock lock;
            previous=manager->getActiveRenderer();
            if (previous!=iray) manager->setActiveRenderer(iray);
            DzElement *holder=nullptr;
            for (auto *e:manager->getRenderElementObjects())
                if (e && e->inherits("DzIrayPropertyHolder")) { holder=e; break; }
            if (manager->getActiveRenderer()!=iray || !holder || !configure(holder,high))
                return QStringLiteral("Iray 렌더 설정 확인");
            local.copyFrom(manager->getRenderOptions());
            local.setRenderType(DzRenderOptions::Software);
            local.setRenderImgToId(DzRenderOptions::DirectToFile);
            local.setRenderImgFilename(path);
            local.setRenderCurrentFrame(true);
            local.setRenderViewport(false);
            local.setAspectConstrain(false);
            local.setImageSize(size);
            local.setShowPreview(false);
        }
        if (!manager->doRender(&local)) return QStringLiteral("렌더 취소 또는 실패");
        {
            QImageReader png(path,"png");
            if (!png.canRead() || png.size()!=size) return QStringLiteral("PNG 저장 실패 · 경로 확인");
            if (transparent && !png.read().hasAlphaChannel()) return QStringLiteral("PNG 알파 채널 확인 실패");
        }
        if (!QFile::rename(path,dir.filePath(name))) {
            staging.setAutoRemove(false);
            dzApp->writeToLog(QStringLiteral("DirectPose: PNG retained in ")+path,true);
            return QStringLiteral("PNG 이동 실패 · 로그 경로 확인");
        }
        return {};
    }
};
} // namespace direct
