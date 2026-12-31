#include "dzapp.h"
#include "dzversion.h"
#include "dzplugin.h"
#include "dzmainwindow.h"
#include "dzviewportmgr.h"
#include "dzviewport.h"
#include "dz3dviewport.h"
#include "dzundostack.h"
#include "direct_overlay.h"
#include "direct_projection.h"
#include "direct_rig.h"
#include "direct_solver.h"
#include "direct_body.h"
#include "direct_pelvis.h"
#include "direct_contact.h"
#include "direct_snap.h"
#include "direct_wardrobe.h"
#include "direct_indent.h"
#include "direct_camera.h"
#include "direct_studio_bar.h"
#include "direct_detail_bar.h"
#include "direct_dforce.h"
#include "direct_gaze.h"
#include <QMenu>
#include <QApplication>
#include <QElapsedTimer>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QProgressBar>
#include <QScopedValueRollback>
#include <QTimer>
#include <QWindow>
#include <memory>

namespace direct {
static void log(const QString &s) { dzApp->writeToLog(QStringLiteral("DirectPose: ") + s, true); }

class Overlay : public QWidget {
public:
    Hud hud;
    StudioHud bar;
    DetailHud details;
    StudioBar studioBar() const {
        const int reserve=hud.enabled && !hud.actor.isEmpty()?details.studioReserve():0;
        return StudioBar(size(),hud,bar,reserve);
    }
    DetailBar detailBar() const {
        return DetailBar(size(),hud.enabled?studioBar().bounds():QRectF{},
                         details,!hud.actor.isEmpty());
    }
    explicit Overlay(QWidget *owner) : QWidget(owner, Qt::Tool | Qt::FramelessWindowHint |
        Qt::WindowDoesNotAcceptFocus | Qt::WindowTransparentForInput | Qt::NoDropShadowWindowHint) {
        setObjectName("DirectPoseOverlay");
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_ShowWithoutActivating);
        setAttribute(Qt::WA_TransparentForMouseEvents);
    }
private:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setCompositionMode(QPainter::CompositionMode_Source);
        p.fillRect(rect(),Qt::transparent);
        p.setCompositionMode(QPainter::CompositionMode_SourceOver);
        direct::paint(p,size(),hud);
        studioBar().paint(p,bar);
        detailBar().paint(p,details);
    }
};

class Controls : public QObject {
    QPointer<DzMainWindow> main;
    QPointer<Dz3DViewport> view;
    QPointer<Overlay> layer;
    QTimer timer;
    bool dirty = true, projectionError = false, changing = false;
    bool toolChanged = true, restoreActivePose = false;
    Rig rig;
    Projection camera, frozen;
    CameraNavigation navigation;
    Studio studio;
    QTimer studioNotice;
    QElapsedTimer physicsCheck;
    QTimer physicsNotice;
    QString targetSummary;
    wardrobe::Wardrobe wardrobe;
    QElapsedTimer wardrobeCheck;
    int wardrobeUndo=-1;
    QElapsedTimer elapsed;
    int elapsedSecond=-1;
    Solver solver;
    UpperBody body;
    PinnedPose pinned;
    FigureMove figure;
    std::unique_ptr<SurfaceSnap> snap;
    BodyIndent indentation;
    ShoulderFollow shoulder;
    EndTurn endTurn;
    HandShape shape;
    std::array<Hand,2> hands;
    Expressions expressions;
    using D=DetailAction;
    QQuaternion orientation;
    QHash<DzSkeleton*,unsigned> actorPins;
    QTimer notice;
    std::unique_ptr<DzUndoStackHold> undo;
    QPointF last, travel, tangent;
    QVector3D tip;
    float depth = 0, reach = 0, wheelAngle = 0;
    bool turning=false, whole=false;
    int drag = -1;

    bool available() const {
        return main && layer && !dzApp->isClosing() && dzScene && !dzScene->isLoading()
            && !dzApp->hasActiveModalWidget() && !QApplication::activePopupWidget()
            && main->isVisible() && !main->isMinimized();
    }
    bool detailDrag() const { return layer && DetailHud::continuous(layer->details.pressed); }
    void finish(bool keep) {
        navigation.stop();
        const auto edit=layer?layer->details.pressed:D::None;
        if (layer) layer->details.pressed=D::None;
        if (drag < 0 && !DetailHud::continuous(edit)) return;
        drag = -1;
        snap.reset();
        if (layer) {
            layer->hud.dragging = layer->hud.hovered = -1;
            layer->hud.rotating = layer->hud.showAxes = layer->hud.shaping = false;
            layer->hud.fine=false;
            layer->hud.readout.clear();
            layer->hud.contact.clear();
            layer->hud.limited = false;
            layer->update();
        }
        if (view && QWidget::mouseGrabber() == view) view->releaseMouse();
        if (undo) {
            auto held = std::move(undo);
            if (keep) held->accept(DetailHud::expression(edit)?QStringLiteral("표정 조절"):
                                   edit==D::Pad?QStringLiteral("시선 방향"):
                                   edit!=D::None?QStringLiteral("손가락 조작"):QStringLiteral("직접 관절 조작"));
            else held->cancel();
            indentation.request();
        }
    }
    void invalidate() {
        finish(false);
        dirty = true;
    }
    bool validDrag() const {
        if (drag==PinnedPose::Handle)
            return whole ? rig.actor && rig.hip : rig.hasHip();
        return drag>=0 && rig.actor && (drag>=UpperBody::Torso ? rig.hasBody() : rig.limbs[drag%4].valid());
    }
    void markers() {
        auto &hud = layer->hud;
        hud.hasHip=rig.actor && rig.hip;
        QVector<Marker> next;
        QString actor;
        if (hud.enabled && rig.actor && rig.actor->isVisibleInViewport()) {
            actor = rig.actor->getLabel();
            if (actor.isEmpty()) actor = rig.actor->getName();
            if (camera.read(view)) {
                auto add=[&](int id, QVector3D point) {
                    QPointF pos;
                    if (camera.project(point,pos) && QRectF(view->rect()).contains(pos))
                        next.push_back({pos,id});
                };
                for (int id=0; id<8; ++id) {
                    const Chain &c = rig.limbs[id%4];
                    if (!c.valid()) continue;
                    auto node = id<4 ? c.tip : c.lower;
                    add(id,position(node->getWSPos()));
                }
                if (rig.hasBody()) {
                    for (int id : {UpperBody::Torso,UpperBody::Head})
                        add(id,UpperBody::anchor(rig,id));
                }
                if (rig.hasHip() || (hud.figure && rig.hip))
                    add(PinnedPose::Handle,position(rig.hip->getWSPos()));
                if (hud.showAxes && drag>=0) {
                    DzNode *node=drag==PinnedPose::Handle?static_cast<DzNode*>(rig.hip.data())
                                                         :rig.limbs[drag%4].tip.data();
                    const auto point=position(node->getWSPos());
                    const auto q=worldRotation(node);
                    QVector3D edge;
                    if (camera.pull(point,{31,0},0,edge)) {
                        for (int i=0;i<3;i++) {
                            QVector3D axis;
                            axis[i]=(edge-point).length();
                            if (!camera.project(point+q.rotatedVector(axis),hud.axes[i]))
                                hud.showAxes=false;
                        }
                    }
                }
            } else if (!projectionError) {
                log("viewport ray unavailable");
                projectionError = true;
            }
        }
        bool same = hud.actor==actor && next.size()==hud.markers.size();
        for (int i=0; same && i<next.size(); ++i)
            same = next[i].id == hud.markers[i].id && QLineF(next[i].point,hud.markers[i].point).length()<.1;
        if (!same) {
            hud.actor=actor;
            hud.markers=std::move(next);
            if (drag<0 && !navigation.active() && !detailDrag())
                hud.hovered=pick(hud,view->mapFromGlobal(QCursor::pos()));
            layer->update();
        }
    }
    // The compact layout starts with ActivePose. A near miss on a small
    // marker should select the figure, not pull an arbitrary finger or limb.
    void syncTool(DzViewportMgr *mgr) {
        if (!mgr || !toolChanged) return;
        toolChanged=false;
        auto active=mgr->getActiveTool();
        auto select=mgr->findTool("DzPickTool");
        auto pose=mgr->findTool("DzEasyPosingTool");
        if (!select || !pose) return;
        if (active!=select) restoreActivePose=false;
        if (layer->hud.enabled && active==pose) {
            mgr->setActiveTool(select);
            restoreActivePose=true;
        } else if (!layer->hud.enabled && restoreActivePose && active==select) {
            restoreActivePose=false;
            mgr->setActiveTool(pose);
        }
    }
    void syncDetails() {
        if (!layer->hud.enabled) return;
        auto &d=layer->details;
        if (d.physicsOpen && drag<0 && !detailDrag()
            && (!physicsCheck.isValid() || physicsCheck.elapsed()>=750)) {
            const auto summary=dforce::Targets().summary();
            if (summary!=targetSummary) {
                targetSummary=summary;
                physicsNotice.stop();
            }
            if (!physicsNotice.isActive() && d.simulation!=summary) {
                d.simulation=summary;
                layer->update();
            }
            physicsCheck.start();
        }
        const bool check=drag<0 && !detailDrag() && (!wardrobeCheck.isValid() || wardrobeCheck.elapsed()>=500
            || wardrobeUndo!=dzUndoStack->getCurrentIndex());
        if (check) {
            wardrobe.syncScene();
            wardrobeUndo=dzUndoStack->getCurrentIndex();
            wardrobeCheck.start();
        }
        if (!rig.actor || layer->hud.actor.isEmpty()) return;
        if (check) {
            // Morphs can be added or removed without changing the selection.
            expressions.bind(rig);
            auto next=wardrobe.items(rig.actor);
            if (d.clothes!=next) {
                if (d.pressed==D::All || DetailHud::piece(d.pressed)) d.pressed=D::None;
                const auto gaps=[](const wardrobe::Items &items) {
                    return std::any_of(items.begin(),items.end(),[](const auto &i){return i.incomplete();});
                };
                const auto warning=QStringLiteral("타샤 · 하체 메시 일부 없음");
                if (gaps(next) && !gaps(d.clothes)) tell(warning);
                else if (!gaps(next) && layer->hud.message==warning) layer->hud.message.clear();
                d.clothes=std::move(next);
                layer->update();
            }
        }
        bool repaint=false;
        auto set=[&](auto &dst,auto value) {
            if (dst!=value) { dst=value; repaint=true; }
        };
        auto enabled=[](const Hand::Row &row) {
            return std::any_of(row.begin(),row.end(),[](const auto &b){return hasTurnAxis(b);});
        };
        for (int s=0;s<2;++s)
            set(d.hands[s],std::any_of(hands[s].digits.begin(),hands[s].digits.end(),enabled));
        if (!d.hands[d.side] && d.hands[d.side^1]) set(d.side,d.side^1);
        const auto &hand=hands[d.side];
        bool match=false;
        for (int i=0;i<5;++i) {
            set(d.digits[i],enabled(hand.digits[i]));
            for (int j=0;j<3;++j)
                if (hand.digits[i][j] && hasTurnAxis(hands[d.side^1].digits[i][j])) match=true;
        }
        set(d.mirror,match);
        if (!d.digits[d.digit] && d.hands[d.side])
            set(d.digit,int(std::find(d.digits.begin(),d.digits.end(),true)-d.digits.begin()));
        if (d.handOpen) {
            const FingerPose pose(hand,d.digit);
            for (int i=0;i<3;++i) {
                const auto v=pose.value(FingerEdit(i));
                auto &old=d.sliders[i];
                if (old.low!=v.low || old.high!=v.high || std::abs(old.value-v.value)>.01f) {
                    old=v;
                    repaint=true;
                }
            }
        }
        const Gaze eyes(rig);
        set(d.gaze,eyes.available());
        set(d.face,expressions.values());
        if (d.eyesOpen) {
            const auto next=eyes.pad();
            if (QLineF(d.point,next).length()>.0005) set(d.point,next);
        }
        if (repaint) layer->update();
    }
    void refresh() {
        if (!layer || changing || layer->details.busy) return;
        if (layer->bar.rendering) {
            // The render manager may have a modal progress window. Leave the
            // non-activating HUD visible, without enabling any posing inputs.
            const int sec=int(elapsed.elapsed()/1000);
            if (sec!=elapsedSecond) {
                elapsedSecond=sec;
                QString progress;
                auto *dialog=QApplication::activeModalWidget();
                auto *meter=dialog?dialog->findChild<QProgressBar*>():nullptr;
                if (meter && meter->isVisible() && meter->maximum()>meter->minimum()
                    && meter->value()>=meter->minimum()) {
                    const int percent=int(100.*(meter->value()-meter->minimum())/
                                          (meter->maximum()-meter->minimum()));
                    progress=QStringLiteral(" %1%").arg(percent);
                }
                layer->bar.status=QStringLiteral("Iray 렌더 중%1 · %2:%3")
                    .arg(progress).arg(sec/60).arg(sec%60,2,10,QLatin1Char('0'));
                layer->update();
            }
            return;
        }
        Dz3DViewport *active = nullptr;
        if (available()) {
            auto mgr = main->getViewportMgr();
            syncTool(mgr);
            auto vp = mgr ? mgr->getActiveViewport() : nullptr;
            if (vp) active = vp->get3DViewport();
        }
        if (!active || !active->isVisible() || active->width()<100 || active->height()<100) {
            finish(false);
            layer->bar.hot=layer->bar.pressed=StudioAction::None;
            layer->hide();
            return;
        }
        if (view != active) {
            invalidate();
            layer->bar.hot=layer->bar.pressed=StudioAction::None;
            view = active;
        }
        if (navigation.active() && !navigation.matches(view)) navigation.stop();
        QRect area(view->mapToGlobal(QPoint()),view->size());
        if (area != layer->geometry()) {
            finish(false);
            layer->setGeometry(area);
        }
        if (dirty) {
            DzSkeleton *previous=rig.actor.data();
            rig=resolveRig();
            wardrobe.clear(true);
            for (int i=0;i<2;++i) hands[i].bind(rig.limbs[i],i);
            dirty=false;
            auto *actor=rig.actor.data();
            if (actor && !actorPins.contains(actor)) {
                actorPins.insert(actor,0x0cu); // Plant both feet until individually released.
                connect(actor,&QObject::destroyed,this,[this,actor]{actorPins.remove(actor);});
            }
            auto &hud=layer->hud;
            hud.pins=actorPins.value(actor,0);
            for (int i=0;i<4;++i) if (!rig.limbs[i].valid()) hud.pins &= ~(0x11u<<i);
            if (actor!=previous) {
                hud.figure=false;
                hud.message.clear();
                hud.hovered=-1;
                layer->details.firstItem=0;
                layer->details.deleting.clear();
            }
            wardrobeCheck.invalidate();
            indentation.request();
            layer->update();
        }
        if (drag>=0 && !validDrag()) finish(false);
        if (drag<0 && !detailDrag() && dzApp->getRenderMgr() && !dzApp->getRenderMgr()->isRendering())
            indentation.sync(rig,layer->hud.enabled && layer->details.indent);
        auto &bar=layer->bar;
        const bool iray=irayView(view);
        const auto output=outputSize(dzApp->getRenderMgr(),view->size(),bar.high);
        if (bar.iray!=iray || bar.output!=output || bar.lighting!=studio.preset
            || bar.transparent!=studio.transparent) {
            bar.iray=iray;
            bar.output=output;
            bar.lighting=studio.preset;
            bar.transparent=studio.transparent;
            layer->update();
        }
        markers();
        syncDetails();
        if (!layer->isVisible()) layer->show();
    }
    enum class Option { Pin, Level, Floor, Flatten, Mirror, Figure };
    void tell(const QString &message) {
        layer->details.deleting.clear();
        layer->hud.message=message;
        notice.start(2200);
        layer->update();
    }
    void studioStatus(const QString &message,bool error) {
        layer->bar.status=message;
        layer->bar.error=error;
        studioNotice.start(8000);
        layer->update();
        log(message);
    }
    void renderPng() {
        if (!layer) return;
        auto &bar=layer->bar;
        auto *mgr=dzApp->getRenderMgr();
        QString name,error;
        if (mgr && available() && view && view->getCamera()) {
            wardrobe.syncScene();
            if (layer->details.indent && indentation.sync(rig,true) && indentation.waiting()) {
                QTimer::singleShot(33,this,&Controls::renderPng);
                return;
            }
            IrayRender render(mgr);
            error=render.save(bar.output,bar.high,bar.transparent,name);
        } else error=QStringLiteral("렌더할 뷰포트 확인");
        bar.rendering=false;
        studioStatus(error.isEmpty()?QStringLiteral("저장 · ")+name:error,!error.isEmpty());
        refresh();
    }
    void studioCommand(StudioAction action) {
        using A=StudioAction;
        auto &bar=layer->bar;
        if (action==A::Fold) {
            bar.expanded=!layer->studioBar().expanded();
            if (bar.expanded) layer->details.preferred=D::None;
        }
        else if (action==A::Draft || action==A::Final) bar.high=action==A::Final;
        else if (action==A::None || action==A::Surface) return;
        else if (!view->getCamera() || !dzApp->getRenderMgr() || dzApp->getRenderMgr()->isRendering())
            studioStatus(QStringLiteral("렌더 상태와 카메라 확인"),true);
        else if (action==A::Render) {
            studioNotice.stop();
            bar.error=false;
            bar.rendering=true;
            elapsedSecond=-1;
            elapsed.start();
            // Finish dispatching the mouse release before entering DAZ's renderer.
            QTimer::singleShot(0,this,&Controls::renderPng);
        } else {
            QScopedValueRollback<bool> guard(changing,true);
            QString error;
            if (action==A::Preview) {
                if (!switchPreview(view)) error=QStringLiteral("뷰포트 그리기 모드 확인");
            } else {
                const bool alpha=action==A::Alpha;
                const auto next=alpha?studio.preset:action==A::Soft?Lighting::Soft:
                    action==A::Rim?Lighting::Rim:action==A::Daylight?Lighting::Daylight:Lighting::Scene;
                const bool transparent=alpha?!studio.transparent:next!=Lighting::Scene && studio.transparent;
                error=studio.apply(next,transparent,view->getCamera(),rig.actor,!alpha);
            }
            if (!error.isEmpty()) studioStatus(error,true);
            else if (bar.error) bar.status.clear();
        }
        refresh();
        layer->update();
    }
    bool canEditDetails(D a) const {
        auto *sim=dzApp->getSimulationMgr();
        return available() && !dirty && view && layer->hud.enabled && !layer->details.busy
            && ((a>=D::Physics && a<=D::Clear) || (rig.actor && rig.actor->isVisibleInViewport()))
            && dzApp->getRenderMgr() && !dzApp->getRenderMgr()->isRendering()
            && (!sim || !sim->isSimulating());
    }
    void simulate(bool clear) {
        if (!layer) return;
        auto &d=layer->details;
        auto *mgr=dzApp->getRenderMgr();
        d.simulation=available() && mgr && !mgr->isRendering()?dforce::run(clear):QStringLiteral("DAZ 작업 상태 확인");
        d.busy=false;
        indentation.request();
        log(d.simulation);
        physicsNotice.start(5500);
        refresh();
        layer->update();
    }
    void updateDeformation() {
        const bool indent=layer->details.indent;
        if (indent) indentation.suspend();
        dzScene->update();
        if (indent) indentation.sync(rig,true);
    }
    void poseCommand(D a,const DetailBar &bar) {
        auto &d=layer->details;
        QScopedValueRollback<bool> guard(changing,true);
        if (a==D::Save) {
            poses::Entry entry;
            if (!poses::save(rig.actor,entry)) { tell(QStringLiteral("포즈 저장 실패")); return; }
            if (d.posesOpen) d.saved.prepend(entry);
            d.firstPose=0;
            tell(QStringLiteral("포즈 저장 완료"));
            return;
        }
        const int index=bar.poseIndex(a);
        if (index<0 || index>=d.saved.size()) return;
        const auto &entry=d.saved[index];
        if (DetailHud::load(a)) {
            bool changed=false;
            const auto message=poses::load(rig.actor,entry,changed);
            if (changed) {
                updateDeformation();
                markers();
            }
            tell(message);
        } else if (entry.file!=d.deleting) {
            tell(QStringLiteral("포즈 영구 삭제 · 확인 또는 Esc 취소"));
            d.deleting=entry.file;
            notice.start(4000);
        } else if (poses::remove(entry)) {
            d.saved.removeAt(index);
            d.firstPose=std::clamp(d.firstPose,0,std::max(0,int(d.saved.size())-1));
            d.hot=D::None;
            tell(QStringLiteral("포즈 삭제 완료"));
        } else tell(QStringLiteral("포즈 삭제 실패 · 파일 확인"));
    }
    void detailCommand(D a) {
        auto &d=layer->details;
        if (!canEditDetails(a) || !d.enabled(a)) return;
        const auto bar=layer->detailBar();
        if (std::find(d.sections.begin(),d.sections.end(),a)!=d.sections.end()) {
            d.preferred=a;
            if (a==D::Hand) d.handOpen=!bar.handExpanded();
            if (a==D::Eyes) d.eyesOpen=!bar.eyesExpanded();
            if (a==D::Face) d.faceOpen=!bar.faceExpanded();
            if (a==D::Wardrobe) d.wardrobeOpen=!bar.wardrobeExpanded();
            if (a==D::Poses) {
                d.posesOpen=!bar.posesExpanded();
                if (d.posesOpen) {
                    d.saved=poses::entries();
                    d.firstPose=0;
                }
            }
            if (a==D::Physics) {
                d.physicsOpen=!bar.physicsExpanded();
                physicsCheck.invalidate();
            }
            const auto next=layer->detailBar();
            if ((a==D::Hand && d.handOpen && !next.handExpanded())
                || (a==D::Eyes && d.eyesOpen && !next.eyesExpanded())
                || (a==D::Face && d.faceOpen && !next.faceExpanded())
                || (a==D::Wardrobe && d.wardrobeOpen && !next.wardrobeExpanded())
                || (a==D::Poses && d.posesOpen && !next.posesExpanded())
                || (a==D::Physics && d.physicsOpen && !next.physicsExpanded()))
                tell(QStringLiteral("스튜디오 접기 또는 뷰포트 확대"));
        } else if (a==D::Previous || a==D::Next) {
            d.firstItem=bar.turnPage(a==D::Next);
        } else if (a==D::PrevPose || a==D::NextPose) {
            d.firstPose=bar.turnPoses(a==D::NextPose);
        } else if (a==D::Save || DetailHud::load(a) || DetailHud::erase(a)) {
            poseCommand(a,bar);
        } else if (a==D::All || DetailHud::piece(a)) {
            QScopedValueRollback<bool> guard(changing,true);
            const int index=a==D::All?-1:bar.itemIndex(a);
            if (wardrobe.toggle(rig.actor,d.clothes,index)) {
                updateDeformation();
                physicsCheck.invalidate();
            } else tell(QStringLiteral("의상과 표시 설정 확인"));
            wardrobeCheck.invalidate();
        } else if (a==D::Contact) {
            d.contact=!d.contact;
            tell(d.contact?QStringLiteral("표면 접촉 켬 · 바닥과 소품"):QStringLiteral("표면 접촉 끔"));
        } else if (a==D::Indent) {
            QScopedValueRollback<bool> guard(changing,true);
            d.indent=!d.indent;
            if (!indentation.sync(rig,d.indent)) {
                d.indent=false;
                tell(QStringLiteral("인물과 손 관절 확인"));
            } else tell(d.indent?QStringLiteral("신체 눌림 켬"):QStringLiteral("신체 눌림 끔"));
        } else if (a==D::Simulate || a==D::Clear) {
            physicsNotice.stop();
            d.busy=true;
            d.simulation=a==D::Clear?QStringLiteral("시뮬레이션 초기화 중"):QStringLiteral("dForce · 현재 프레임 계산 중");
            layer->update();
            // Leave the mouse event before DAZ enters its modal progress loop.
            QTimer::singleShot(0,this,[this,a]{ simulate(a==D::Clear); });
            return;
        } else if (a==D::ResetFace) {
            QScopedValueRollback<bool> guard(changing,true);
            expressions.bind(rig);
            DzUndoStackHold action;
            if (!dzUndoStack->canPushItems()) {
                action.cancel();
                tell(QStringLiteral("실행 취소 기록 확인"));
            } else if (expressions.reset()) {
                action.accept(QStringLiteral("표정 초기화"));
                updateDeformation();
                tell(QStringLiteral("표정 초기화 완료"));
            } else {
                action.cancel();
                tell(QStringLiteral("초기화할 표정 없음"));
            }
        } else if (a==D::Left || a==D::Right) {
            d.side=int(a)-int(D::Left);
            d.preferred=D::Hand;
            d.handOpen=true;
        } else if (a>=D::Thumb && a<=D::Pinky) d.digit=int(a)-int(D::Thumb);
        else if (a==D::Mirror || a==D::Reset || a==D::Camera || a==D::Forward) {
            QScopedValueRollback<bool> guard(changing,true);
            DzUndoStackHold action;
            bool ok=false,limited=false;
            QString label;
            if (a==D::Mirror) {
                label=QStringLiteral("반대 손에 복사");
                ok=mirrorFingers(hands[d.side],hands[d.side^1],limited);
            } else if (a==D::Reset) {
                label=QStringLiteral("손 초기화");
                for (const auto &row:hands[d.side].digits)
                    for (const auto &joint:row) ok|=resetTurns(joint,limited);
            } else {
                label=a==D::Camera?QStringLiteral("카메라 보기"):QStringLiteral("정면 보기");
                const Gaze eyes(rig);
                ok=a==D::Camera?eyes.camera(view->getCamera(),limited):eyes.reset(limited);
            }
            if (ok) action.accept(label);
            else action.cancel();
            indentation.request();
            dzScene->update();
            tell(!ok?(a==D::Camera?QStringLiteral("얼굴 앞쪽에 카메라 배치"):QStringLiteral("관절 잠금 확인"))
                     :label+(limited?QStringLiteral(" · 가동 한계"):QStringLiteral(" 완료")));
        }
        syncDetails();
        layer->update();
    }
    void moveDetail(QPointF local) {
        auto &d=layer->details;
        const auto a=d.pressed;
        if (!canEditDetails(a) || !d.enabled(a)) { finish(false); return; }
        if (undo && local==last) return;
        last=local;
        const auto value=layer->detailBar().input(a,local);
        QScopedValueRollback<bool> guard(changing,true);
        if (!undo) {
            if (DetailHud::expression(a)) expressions.bind(rig);
            indentation.suspend();
            undo=std::make_unique<DzUndoStackHold>();
            if (!dzUndoStack->canPushItems()) {
                finish(false);
                tell(QStringLiteral("실행 취소 기록 확인"));
                return;
            }
        }
        bool limited=false;
        const bool ok=DetailHud::expression(a)?expressions.apply(DetailHud::part(a),value.x()):
            a==D::Pad?Gaze(rig).manual(value,limited):
            FingerPose(hands[d.side],d.digit).apply(FingerEdit(int(a)-int(D::Curl)),float(value.x()),limited);
        if (!ok) { finish(false); return; }
        layer->hud.limited=limited;
        dzScene->update();
        syncDetails();
        layer->update();
    }
    void command(Option option,int id) {
        if (!layer || !rig.actor || dirty || changing || drag>=0 || !layer->hud.enabled
            || dzApp->isClosing() || dzScene->isLoading()) return;
        auto &hud=layer->hud;
        if (option==Option::Figure) {
            hud.figure=!hud.figure;
            tell(hud.figure?QStringLiteral("전체 이동 · 관절 고정 일시 해제"):detail::pinSummary(hud));
            return;
        }
        const int limb=id%4;
        if (id<0 || (id!=PinnedPose::Handle && (id>=8 || !rig.limbs[limb].valid()))) return;
        if (option==Option::Pin && id<8) {
            const bool on=!(hud.pins & (1u<<id));
            hud.pins &= ~(0x11u<<limb); // One anchor per two-link chain.
            if (on) hud.pins |= 1u<<id;
            actorPins[rig.actor.data()]=hud.pins;
            tell(detail::name(id)+(on?QStringLiteral(" 고정"):QStringLiteral(" 고정 해제")));
            return;
        }
        changing=true;
        DzUndoStackHold action;
        bool ok=false,limited=false;
        QString label;
        if (option==Option::Floor) {
            label=QStringLiteral("바닥에 놓기");
            if (id==PinnedPose::Handle) ok=groundFigure(rig);
            else if (id<4) ok=groundEnd(rig.limbs[id],id>=2,hud.pins & (0x10u<<id),limited);
        } else if (option==Option::Level && id<4) {
            label=QStringLiteral("수평 맞춤");
            ok=levelEnd(rig.limbs[id],id,limited);
        } else if (option==Option::Flatten && id<2) {
            label=QStringLiteral("손가락까지 수평 맞춤");
            ok=PalmContact().align(rig.limbs[id],id,limited);
        } else if (option==Option::Mirror && id<8) {
            label=QStringLiteral("반대편에 복사");
            ok=mirrorLimb(rig,limb,limited);
            if (ok && limb<2) mirrorFingers(hands[limb],hands[limb^1],limited);
        }
        if (ok) action.accept(label);
        else action.cancel();
        indentation.request();
        dzScene->update();
        markers();
        changing=false;
        tell(!ok?QStringLiteral("적용 불가 · 관절 또는 메시 확인")
                :limited?label+QStringLiteral(" · 가동 한계"):label+QStringLiteral(" 완료"));
    }
    void menu(int id,QPoint global) {
        auto *options=new QMenu(main);
        options->setAttribute(Qt::WA_DeleteOnClose);
        QPointer<DzSkeleton> owner=rig.actor;
        auto item=[&](QString text,Option op) {
            options->addAction(text,this,[this,id,owner,op]{
                if (owner && rig.actor==owner) command(op,id);
            });
        };
        if (id==PinnedPose::Handle) {
            item(layer->hud.figure?QStringLiteral("골반 조작"):QStringLiteral("인물 전체 조작"),Option::Figure);
            item(QStringLiteral("인물 전체를 바닥에 놓기\tG"),Option::Floor);
        } else {
            const bool pin=layer->hud.pins & (1u<<id);
            item(pin?QStringLiteral("고정 해제\tCtrl+클릭"):QStringLiteral("위치 고정\tCtrl+클릭"),Option::Pin);
            if (id<4) {
                item(id<2?QStringLiteral("손바닥 수평 맞춤\tF"):QStringLiteral("발바닥 수평 맞춤\tF"),Option::Level);
                item(QStringLiteral("바닥에 놓기\tG"),Option::Floor);
                if (id<2) item(QStringLiteral("손가락까지 수평 맞춤\tH"),Option::Flatten);
            }
            if (rig.limbs[(id%4)^1].valid()) {
                options->addSeparator();
                item(id%4<2?QStringLiteral("반대편 팔에 복사\tM"):QStringLiteral("반대편 다리에 복사\tM"),Option::Mirror);
            }
        }
        options->popup(global);
    }
    bool start(int id,QPointF local,bool shift,bool fingers) {
        frozen=camera;
        auto &hud=layer->hud;
        turning=shift;
        whole=id==PinnedPose::Handle && hud.figure;
        if (id==PinnedPose::Handle) {
            if (whole) {
                if (!figure.begin(rig,turning)) return false;
                reach=std::max(10.f,(position(rig.hip->getWSPos())-position(rig.actor->getWSPos())).length());
            } else {
                if (!pinned.begin(rig,id,turning,hud.pins,frozen)) return false;
                reach=pinned.reach();
            }
            tip=position(rig.hip->getWSPos());
        } else if (id==UpperBody::Torso) {
            if (!pinned.begin(rig,id,false,hud.pins,frozen)) return false;
        } else if (id==UpperBody::Head) {
            if (!body.begin(rig,id,frozen)) return false;
        } else {
            auto &c=rig.limbs[id%4];
            if (!c.valid()) return false;
            if (fingers) {
                if (!shape.begin(c,id)) return false;
            } else if (turning && id<4) {
                if (!endTurn.begin(c,id<2)) return false;
            } else if (!solver.begin(c.upper,c.lower,c.tip,id%4>=2)) return false;
            tip=position(c.tip->getWSPos());
            orientation=worldRotation(c.tip);
            const auto root=position(c.upper->getWSPos()),mid=position(c.lower->getWSPos());
            tangent=frozen.tangent(root,mid,tip,id%2);
            reach=(mid-root).length()+(tip-mid).length();
            if (id<2 && !turning && !fingers) shoulder.begin(c,reach);
        }
        if (layer->details.contact && !turning && !fingers && (id<4 || id==PinnedPose::Handle)) {
            snap=std::make_unique<SurfaceSnap>();
            if (!snap->begin(rig,id,whole,hud.pins)) {
                snap.reset();
                tell(QStringLiteral("접촉 메시 확인 · 표면 접촉 끄기"));
                return true;
            }
        }
        last=local;
        travel={};
        depth=wheelAngle=0;
        drag=id;
        hud.dragging=id;
        hud.message.clear();
        hud.rotating=turning;
        hud.shaping=fingers;
        hud.showAxes=turning && (id<4 || id==PinnedPose::Handle);
        hud.limited=false;
        layer->update();
        view->grabMouse(Qt::ClosedHandCursor);
        return true;
    }
    bool moveLimb(QVector3D target,QPointF offset) {
        const auto &c=rig.limbs[drag%4];
        const unsigned pins=layer->hud.pins;
        if (layer->hud.shaping) return shape.apply(offset,wheelAngle);
        if (turning && drag<4) return endTurn.apply(frozen.turn(offset,wheelAngle));
        bool reached;
        if (drag>=4) {
            const float angle=std::clamp(float(QPointF::dotProduct(tangent,offset))*.012f,-3.14159f,3.14159f);
            reached=turning?solver.fold(float(offset.y())*.55f):solver.apply(target,angle);
        } else if (pins & (0x10u<<drag)) {
            reached=solver.aimLower(target);
        } else {
            const bool follow=drag<2 && shoulder.apply(target);
            reached=solver.apply(target,0,follow);
        }
        if ((pins & (1u<<(drag%4))) && canTurn(c.tip) && !turnTo(c.tip,orientation)) reached=false;
        return reached;
    }
    void move(QPointF local,Qt::KeyboardModifiers mods,float ticks=0) {
        if (drag<0 || changing) return;
        if (!available() || !view || !validDrag()) {
            finish(false);
            return;
        }
        if (ticks==0 && QLineF(local,last).length()<.1) return;
        // Ctrl before press toggles a pin. After press it slows only new
        // input, so entering or leaving precision mode never jumps the pose.
        auto &hud=layer->hud;
        hud.fine=!hud.shaping && mods.testFlag(Qt::ControlModifier);
        travel+=(local-last)*(hud.fine?.1:1.);
        last=local;
        if (hud.fine) ticks*=.1f;
        const QPointF offset=travel;
        QVector3D target=tip;
        const bool translating=!turning && !layer->hud.shaping && (drag<4 || drag==PinnedPose::Handle);
        if (translating) {
            depth=std::clamp(depth+ticks*3.5f,-reach*2.f,reach*2.f);
            if (!frozen.pull(tip,offset,depth,target)) { finish(false); return; }
        } else wheelAngle=std::clamp(wheelAngle+ticks*4.f,-360.f,360.f);
        changing=true;
        if (!undo) {
            indentation.suspend();
            undo=std::make_unique<DzUndoStackHold>();
        }
        auto apply=[&](QVector3D point) {
            if (whole) return turning?figure.rotate(frozen.turn(offset,wheelAngle)):figure.translate(point);
            if (drag==PinnedPose::Handle || drag==UpperBody::Torso)
                return pinned.apply(point,offset,wheelAngle);
            if (drag==UpperBody::Head) return body.apply(offset,wheelAngle);
            return moveLimb(point,offset);
        };
        bool reached;
        if (snap) {
            hud.contact.clear();
            // Updating the scene may invalidate this gesture (e.g. the
            // current frame changed). Keep its transient cache alive locally.
            auto active=std::move(snap);
            const bool valid=active->move(target,[&](QVector3D point,bool &result) {
                result=apply(point);
                dzScene->update();
                return drag>=0 && validDrag();
            },reached,apply);
            if (drag<0) { changing=false; return; }
            snap=std::move(active);
            if (!valid) {
                finish(false);
                changing=false;
                tell(QStringLiteral("접촉 메시 변경 · 조작 취소"));
                return;
            }
            if (snap->snapped && frozen.project(snap->contact.point,hud.contactPoint))
                hud.contact=snap->contact.prop?QStringLiteral("소품 접촉"):QStringLiteral("바닥 접촉");
        } else {
            reached=apply(target);
            dzScene->update();
        }
        hud.limited=!reached;
        if (translating) {
            auto node=drag<4?rig.limbs[drag].tip:rig.hip;
            const int decimals=hud.fine?2:1;
            hud.readout=QStringLiteral("높이 %1 cm · 깊이 변화 %2 cm")
                .arg(node->getWSPos()[1],0,'f',decimals).arg(depth,0,'f',decimals);
        } else if (hud.shaping) {
            hud.readout=QStringLiteral("휠 엄지 굽힘 · Esc 취소");
        } else if (turning && drag>=4 && drag<8) {
            hud.readout=QStringLiteral("굽힘 변화 %1°").arg(offset.y()*.55,0,'f',1);
        } else if (turning) {
            const double gain=drag==PinnedPose::Handle && !whole?.32:.45;
            hud.readout=QStringLiteral("상하 %1° · 좌우 %2° · 휠 %3°")
                .arg(offset.y()*gain,0,'f',1).arg(offset.x()*gain,0,'f',1).arg(wheelAngle,0,'f',1);
        }
        markers();
        layer->update();
        changing=false;
    }
    bool inViewport(QObject *watched,QPointF local) const {
        if (!QRectF(view->rect()).contains(local)) return false;
        if (auto widget=qobject_cast<QWidget*>(watched))
            return widget==view || view->isAncestorOf(widget);
        // Qt3D can deliver events to a child QWindow rather than its QWidget.
        if (auto window=qobject_cast<QWindow*>(watched)) {
            while (window->parent()) window=window->parent();
            return window==view->window()->windowHandle();
        }
        return false;
    }
    bool eventFilter(QObject *watched,QEvent *e) override {
        if (!layer || changing || layer->bar.rendering || layer->details.busy) return false;
        auto type=e->type();
        auto &bar=layer->bar;
        if (!layer->details.deleting.isEmpty()) {
            const bool escape=(type==QEvent::KeyPress || type==QEvent::ShortcutOverride)
                && static_cast<QKeyEvent*>(e)->key()==Qt::Key_Escape;
            if (escape || type==QEvent::ApplicationDeactivate || type==QEvent::MouseButtonPress) {
                const bool confirm=type==QEvent::MouseButtonPress && view
                    && DetailHud::erase(layer->detailBar().hit(view->mapFromGlobal(
                        static_cast<QMouseEvent*>(e)->globalPosition())));
                if (!confirm && type!=QEvent::ShortcutOverride) {
                    layer->details.deleting.clear();
                    layer->hud.message.clear();
                    layer->update();
                }
                if (escape) { e->accept(); return true; }
            }
        }
        if (type==QEvent::ApplicationDeactivate || (type==QEvent::Hide && watched==view)) {
            bar.pressed=StudioAction::None;
            if (!detailDrag()) layer->details.pressed=D::None;
        }
        if (drag>=0 || navigation.active() || detailDrag()) {
            if (type==QEvent::ApplicationDeactivate || (type==QEvent::Hide && watched==view)) {
                finish(false);
                return false;
            }
            if (type==QEvent::KeyPress || type==QEvent::ShortcutOverride) {
                auto key=static_cast<QKeyEvent*>(e);
                if ((drag>=0 || detailDrag()) && key->modifiers().testFlag(Qt::ControlModifier) &&
                    (key->key()==Qt::Key_Z || key->key()==Qt::Key_Y)) {
                    e->accept();
                    return true;
                }
                if (key->key()==Qt::Key_Escape) {
                    e->accept();
                    if (type==QEvent::KeyPress) {
                        if (navigation.active()) navigation.stop(true);
                        else finish(false);
                    }
                    return true;
                }
            }
            if (detailDrag() && type==QEvent::Wheel) { e->accept(); return true; }
            if (drag>=0 && type==QEvent::Wheel) {
                auto wheel=static_cast<QWheelEvent*>(e);
                if (drag<4 || drag>=UpperBody::Torso) move(last,wheel->modifiers(),wheel->angleDelta().y()/120.f);
                e->accept();
                return true;
            }
        }
        if ((type==QEvent::KeyPress || type==QEvent::ShortcutOverride) && drag<0 && !navigation.active() && !detailDrag()
            && view && layer->isVisible() && layer->hud.enabled && available()
            && (watched==view || QApplication::activeWindow()==main)) {
            auto *key=static_cast<QKeyEvent*>(e);
            const int id=layer->hud.hovered;
            const bool level=key->key()==Qt::Key_F && id>=0 && id<4;
            const bool floor=key->key()==Qt::Key_G && ((id>=0 && id<4) || id==PinnedPose::Handle);
            const bool mirror=key->key()==Qt::Key_M && id>=0 && id<8;
            const bool flatten=key->key()==Qt::Key_H && id>=0 && id<2;
            auto focus=QApplication::focusWidget();
            if ((level || floor || mirror || flatten) && key->modifiers()==Qt::NoModifier
                && (watched==view || !focus || focus==view || view->isAncestorOf(focus))) {
                if (type==QEvent::KeyPress && !key->isAutoRepeat())
                    command(level?Option::Level:floor?Option::Floor:flatten?Option::Flatten:Option::Mirror,id);
                e->accept();
                return true;
            }
        }
        if (type!=QEvent::MouseButtonPress && type!=QEvent::MouseButtonDblClick &&
            type!=QEvent::MouseButtonRelease && type!=QEvent::MouseMove && type!=QEvent::Wheel)
            return false;
        if (!view || !layer->isVisible()) return false;
        if (navigation.active() && (!navigation.matches(view) || !available())) navigation.stop();
        if (type==QEvent::Wheel) {
            if (!layer->hud.enabled || !available()) return false;
            auto *wheel=static_cast<QWheelEvent*>(e);
            if (!wheel->angleDelta().y() && !wheel->pixelDelta().y()) return false;
            // Shift or Ctrl may still be held after a handle drag. Passing
            // that wheel through to DAZ creates a scene-camera undo entry.
            if (!navigation.active() && !inViewport(watched,view->mapFromGlobal(wheel->globalPosition())))
                return false;
            auto point=view->mapFromGlobal(wheel->globalPosition());
            if (!navigation.active() && (layer->studioBar().hit(point)!=StudioAction::None
                || layer->detailBar().hit(point)!=D::None)) {
                e->accept();
                return true;
            }
            navigation.wheel(view,main->getViewportMgr(),wheel);
            e->accept();
            return true;
        }
        auto mouse=static_cast<QMouseEvent*>(e);
        const QPointF local=view->mapFromGlobal(mouse->globalPosition());
        if (detailDrag()) {
            if (type==QEvent::MouseMove) {
                if (mouse->buttons() & Qt::LeftButton) moveDetail(local);
                else finish(false);
            } else if (type==QEvent::MouseButtonRelease && mouse->button()==Qt::LeftButton) {
                moveDetail(local);
                finish(true);
            } else if (type==QEvent::MouseButtonPress && mouse->button()==Qt::RightButton)
                finish(false);
            e->accept();
            return true;
        }
        if (drag>=0) {
            if (type==QEvent::MouseMove) {
                if (mouse->buttons() & Qt::LeftButton) move(local,mouse->modifiers());
                else finish(false);
            } else if (type==QEvent::MouseButtonRelease && mouse->button()==Qt::LeftButton) {
                move(local,mouse->modifiers());
                finish(true);
            } else if (type==QEvent::MouseButtonPress && mouse->button()==Qt::RightButton)
                finish(false);
            e->accept();
            return true;
        }
        auto &hud=layer->hud;
        if (navigation.active()) {
            if (type==QEvent::MouseMove) {
                if (navigation.held(mouse->buttons())) navigation.move(local);
                else navigation.stop();
            } else if (type==QEvent::MouseButtonRelease && navigation.released(mouse->button())) {
                navigation.move(local);
                // Bypass this filter only during synchronous native click delivery.
                QScopedValueRollback<bool> replay(changing,true);
                if (!navigation.finish()) return false;
            }
            e->accept();
            return true;
        }
        const bool inside=inViewport(watched,local);
        auto &d=layer->details;
        const auto detail=inside?layer->detailBar().hit(local):D::None;
        if (detail!=d.hot) {
            d.hot=detail;
            if (detail!=D::None) hud.hovered=-1;
            layer->update();
        }
        const auto hit=inside?layer->studioBar().hit(local):StudioAction::None;
        if (hit!=bar.hot) {
            bar.hot=hit;
            if (hit!=StudioAction::None) hud.hovered=-1;
            layer->update();
        }
        // A DAZ tool may have grabbed a drag outside the bar while handles
        // were disabled. Never intercept its move or release over a button.
        if (bar.pressed==StudioAction::None && d.pressed==D::None && (type==QEvent::MouseButtonRelease
            || (type==QEvent::MouseMove && mouse->buttons()!=Qt::NoButton))) return false;
        if (d.pressed!=D::None || (detail!=D::None && bar.pressed==StudioAction::None)) {
            if (type==QEvent::MouseButtonRelease && mouse->button()==Qt::LeftButton) {
                const auto pressed=d.pressed;
                d.pressed=D::None;
                if (detail==pressed) detailCommand(detail);
            } else if (type==QEvent::MouseButtonPress && mouse->button()==Qt::LeftButton
                       && canEditDetails(detail)) {
                d.pressed=d.enabled(detail)?detail:D::Surface;
                if (detailDrag()) {
                    hud.message.clear();
                    view->grabMouse(detail==D::Pad?Qt::CrossCursor:Qt::SizeHorCursor);
                    moveDetail(local);
                }
            }
            if (type!=QEvent::MouseMove) layer->update();
            e->accept();
            return true;
        }
        if (hit!=StudioAction::None || bar.pressed!=StudioAction::None) {
            if (type==QEvent::MouseButtonRelease && mouse->button()==Qt::LeftButton) {
                const auto pressed=bar.pressed;
                bar.pressed=StudioAction::None;
                if (hit==pressed && available()) studioCommand(hit);
            } else if (type==QEvent::MouseButtonPress && mouse->button()==Qt::LeftButton && available())
                bar.pressed=hit;
            if (type!=QEvent::MouseMove) layer->update();
            e->accept();
            return true;
        }
        if (type==QEvent::MouseMove) {
            int hot=pick(hud,local);
            if (hud.hovered!=hot) { hud.hovered=hot; layer->update(); }
            return false;
        }
        const bool shift=mouse->modifiers()==Qt::ShiftModifier;
        const bool control=mouse->modifiers()==Qt::ControlModifier;
        const bool fingers=mouse->modifiers()==(Qt::ShiftModifier|Qt::ControlModifier);
        const bool right=mouse->button()==Qt::RightButton;
        const bool middle=mouse->button()==Qt::MiddleButton;
        if ((!right && !middle && mouse->button()!=Qt::LeftButton)
            || (!shift && !control && !fingers && mouse->modifiers()!=Qt::NoModifier)
            || !inViewport(watched,local) || !available()) return false;
        if (toggleRect(view->size()).contains(local)) {
            if (shift || control || fingers || right || middle) return false;
            hud.enabled=!hud.enabled;
            if (!hud.enabled) {
                layer->details.indent=false;
                indentation.sync(rig,false);
            }
            wardrobe.setEnabled(hud.enabled);
            wardrobeCheck.invalidate();
            toolChanged=true;
            hud.hovered=-1;
            refresh();
            layer->update();
        } else {
            if (!hud.enabled) return false;
            refresh();
            const int id=pick(hud,local);
            const auto area=detail::modeArea(toggleRect(view->size()),view->size());
            if (fingers && (right || id<0 || id>1)) return false;
            if (hud.hasHip && area.contains(local)) {
                if (right || middle || control || shift || fingers) return false;
                if (hud.figure!=(local.x()>=area.center().x())) command(Option::Figure,PinnedPose::Handle);
            } else if (id<0) {
                if (mouse->modifiers()!=Qt::NoModifier || mouse->buttons()!=mouse->button()
                    || !navigation.begin(view,main->getViewportMgr(),watched,mouse,local)) return false;
                hud.hovered=-1;
                layer->update();
            } else if (middle) return false;
            else if (right && !control && !shift && (id<8 || id==PinnedPose::Handle))
                menu(id,mouse->globalPosition().toPoint());
            else if (control && !right && id<8) command(Option::Pin,id);
            else if (control || right || (shift && id>=8 && id!=PinnedPose::Handle)) return false;
            else if (!start(id,local,shift,fingers)) tell(QStringLiteral("조작 불가 · 관절 잠금 확인"));
        }
        e->accept();
        return true;
    }
public:
    explicit Controls(DzMainWindow *host) : main(host), layer(new Overlay(host)) {
        physicsNotice.setSingleShot(true);
        studioNotice.setSingleShot(true);
        connect(&studioNotice,&QTimer::timeout,this,[this]{
            if (layer && layer->details.pressed!=D::None) { studioNotice.start(500); return; }
            if (layer) { layer->bar.status.clear(); layer->update(); }
        });
        connect(dzScene,&DzScene::sceneClearStarting,this,[this]{
            if (layer) {
                layer->details.indent=false;
                layer->details.clothes.clear();
            }
            indentation.clear();
            wardrobe.clear();
            studio.forget();
            physicsNotice.stop();
            physicsCheck.invalidate();
            if (layer) layer->bar.status.clear();
        });
        notice.setSingleShot(true);
        connect(&notice,&QTimer::timeout,this,[this]{
            if (layer) {
                layer->details.deleting.clear();
                layer->hud.message.clear();
                layer->update();
            }
        });
        QObject::connect(&timer,&QTimer::timeout,this,&Controls::refresh);
        QObject::connect(main->getViewportMgr(),&DzViewportMgr::activeToolSwitched,this,[this]{
            toolChanged=true;
        });
        QObject::connect(dzScene,&DzScene::primarySelectionChanged,this,&Controls::invalidate);
        QObject::connect(dzScene,&DzScene::nodeAdded,this,&Controls::invalidate);
        QObject::connect(dzScene,&DzScene::aboutToRemoveNode,this,&Controls::invalidate);
        QObject::connect(dzScene,&DzScene::sceneCleared,this,&Controls::invalidate);
        QObject::connect(dzScene,&DzScene::currentTimeChanged,this,[this]{
            finish(false);
            indentation.request();
        });
        if (auto *mgr=dzApp->getRenderMgr()) {
            connect(mgr,&DzRenderMgr::renderStarting,this,[this]{ wardrobe.syncScene(); });
            connect(mgr,&DzRenderMgr::renderFinished,this,[this]{ indentation.request(); });
        }
        qApp->installEventFilter(this);
        timer.start(33);
    }
    ~Controls() override {
        timer.stop();
        qApp->removeEventFilter(this);
        finish(false);
        indentation.clear();
        wardrobe.clear();
        delete layer.data();
    }
};

class Plugin final : public DzPlugin {
    std::unique_ptr<Controls> controls;
    void attach() {
        if (dzApp->isClosing()) return;
        auto main = dzApp->getInterface();
        if (!main || !dzScene || dzApp->isStarting()) {
            QTimer::singleShot(250,this,[this]{attach();});
            return;
        }
        controls=std::make_unique<Controls>(main);
        log("ready");
    }
public:
    Plugin() : DzPlugin("Direct Pose") {}
    void startup() override {
        DzPlugin::startup();
        auto instance=dzApp->instanceName();
        if (instance=="TashaPoseSDK" || instance=="TashaPoseSDKLab")
            QTimer::singleShot(250,this,[this]{attach();});
    }
    void shutdown() override {
        controls.reset();
        DzPlugin::shutdown();
    }
};
} // namespace direct
using DirectPosePlugin = direct::Plugin;
DZ_CUSTOM_PLUGIN_DEFINITION(DirectPosePlugin);
DZ_PLUGIN_AUTHOR("DAZ Quick");
DZ_PLUGIN_VERSION(2,12,1,0);
DZ_PLUGIN_DESCRIPTION(QStringLiteral("Pose figures, save and load poses, adjust fingers, gaze and facial expressions, toggle wardrobe items, indent skin and clothing, snap to surfaces, simulate with dForce, navigate the camera and render PNGs with NVIDIA Iray."));
