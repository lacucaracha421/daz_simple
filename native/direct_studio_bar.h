#pragma once
#include "direct_overlay.h"
#include "direct_studio.h"

namespace direct {

enum class StudioAction { None, Surface, Fold, Preview, Scene, Soft, Rim, Daylight, Alpha, Draft, Final, Render };

struct StudioHud {
    bool expanded=true, iray=false, high=false, transparent=false;
    bool rendering=false, error=false;
    Lighting lighting=Lighting::Scene;
    StudioAction hot=StudioAction::None, pressed=StudioAction::None;
    QSize output;
    QString status;
};

// Painting and dispatch share the same logical-pixel geometry. The header
// stays available when the pose tool or the rest of the studio is closed.
class StudioBar {
    using Action=StudioAction;
    QRectF panel;
    std::array<QRectF,int(Action::Render)+1> areas{};
    bool open=false;
    QRectF &area(Action a) { return areas[int(a)]; }
    QRectF area(Action a) const { return areas[int(a)]; }
public:
    StudioBar(QSize size,const Hud &pose,const StudioHud &s,int reserve=0) {
        const auto toggle=toggleRect(size);
        const qreal x=toggle.x(),w=qMin(244.,size.width()-2*x);
        const qreal y=toggle.bottom()+6+(pose.enabled?(pose.actor.isEmpty()?34:70):0);
        const int footer=s.status.isEmpty()?0:24;
        if (w<210 || y+32+footer>size.height()-4) return;
        open=s.expanded && y+136+footer+reserve<=size.height()-4;
        panel={x,y,w,qreal((open?136:32)+footer)};
        area(Action::Fold)={x,y,w-96,32};
        area(Action::Preview)={x+w-96,y,96,32};
        if (!open) return;
        const qreal step=(w-12)/4;
        int i=0;
        for (auto a:{Action::Scene,Action::Soft,Action::Rim,Action::Daylight}) {
            area(a)={x+6+i*step,y+35,step,28};
            ++i;
        }
        area(Action::Alpha)={x+6,y+67,w-134,28};
        area(Action::Draft)={x+w-128,y+67,70,28};
        area(Action::Final)={x+w-58,y+67,52,28};
        area(Action::Render)={x+6,y+100,w-12,30};
    }
    QRectF bounds() const { return panel; }
    bool expanded() const { return open; }
    Action hit(QPointF local) const {
        if (!panel.contains(local)) return Action::None;
        for (int i=int(Action::Fold);i<=int(Action::Render);++i)
            if (areas[i].contains(local)) return Action(i);
        return Action::Surface;
    }
    void paint(QPainter &p,const StudioHud &s) const {
        if (panel.isEmpty()) return;
        using namespace detail;
        p.save();
        p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
        box(p,panel);
        auto highlight=[&](Action a,bool selected=false) {
            const bool hot=s.hot==a && !s.rendering;
            if (!hot && !selected) return;
            p.setPen(Qt::NoPen);
            p.setBrush(hot && s.pressed==a?QColor(70,102,110)
                :selected?QColor(52,76,84):QColor(47,59,70));
            p.drawRoundedRect(area(a).adjusted(1,1,-1,-1),3,3);
        };
        auto segment=[&](Action a,const QString &title,bool selected) {
            highlight(a,selected);
            p.setFont(font(selected));
            p.setPen(selected?text():muted());
            p.drawText(area(a),Qt::AlignCenter,title);
        };
        if (s.rendering) p.setOpacity(.65);
        const auto fold=area(Action::Fold);
        highlight(Action::Fold);
        const auto c=QPointF(fold.left()+14,fold.center().y());
        p.setPen(QPen(muted(),1.6,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
        QPolygonF arrow;
        if (open) arrow<<c+QPointF(-4,-2)<<c+QPointF(0,2)<<c+QPointF(4,-2);
        else arrow<<c+QPointF(-2,-4)<<c+QPointF(2,0)<<c+QPointF(-2,4);
        p.drawPolyline(arrow);
        label(p,fold.adjusted(26,0,-1,0),QStringLiteral("스튜디오 · 렌더"),text(),true);
        const auto preview=area(Action::Preview);
        highlight(Action::Preview);
        label(p,preview.adjusted(7,0,-27,0),QStringLiteral("Iray 보기"),s.iray?leftSide():muted(),s.iray);
        const QRectF track(preview.right()-32,preview.center().y()-6,22,12);
        p.setPen(Qt::NoPen);
        p.setBrush(s.iray?leftSide():QColor(88,102,117));
        p.drawRoundedRect(track,6,6);
        p.setBrush(s.iray?QColor(20,26,33):text());
        p.drawEllipse(QPointF(track.left()+(s.iray?16:6),track.center().y()),4,4);

        if (open) {
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(9,14,20,145));
            p.drawRoundedRect(area(Action::Scene).united(area(Action::Daylight)),4,4);
            p.drawRoundedRect(area(Action::Draft).united(area(Action::Final)),4,4);
            segment(Action::Scene,panel.width()<236?QStringLiteral("기본"):QStringLiteral("장면 기본"),
                    s.lighting==Lighting::Scene);
            segment(Action::Soft,QStringLiteral("소프트"),s.lighting==Lighting::Soft);
            segment(Action::Rim,QStringLiteral("림 조명"),s.lighting==Lighting::Rim);
            segment(Action::Daylight,QStringLiteral("주광"),s.lighting==Lighting::Daylight);
            segment(Action::Draft,QStringLiteral("미리보기"),!s.high);
            segment(Action::Final,QStringLiteral("최종"),s.high);

            const auto alpha=area(Action::Alpha);
            highlight(Action::Alpha);
            const QRectF check(alpha.left()+5,alpha.center().y()-6.5,13,13);
            p.setPen(QPen(s.transparent?leftSide():muted(),1));
            p.setBrush(s.transparent?QBrush(leftSide()):QBrush(Qt::NoBrush));
            p.drawRoundedRect(check,2,2);
            if (s.transparent) {
                p.setPen(QPen(QColor(20,26,33),1.8,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
                QPolygonF tick;
                tick<<check.topLeft()+QPointF(3,7)<<check.topLeft()+QPointF(5.5,9.5)
                    <<check.topLeft()+QPointF(10,4);
                p.drawPolyline(tick);
            }
            label(p,alpha.adjusted(25,0,0,0),QStringLiteral("투명 배경"),text());
            const auto render=area(Action::Render);
            p.setPen(Qt::NoPen);
            p.setBrush(s.pressed==Action::Render?leftSide().darker(115):
                s.hot==Action::Render?leftSide().lighter(110):leftSide());
            p.drawRoundedRect(render,3,3);
            auto ink=QColor(15,34,38);
            label(p,render.adjusted(11,0,0,0),s.rendering?QStringLiteral("렌더 중"):QStringLiteral("PNG 렌더"),ink,true);
            p.setFont(font());
            p.setPen(ink);
            p.drawText(render.adjusted(0,0,-11,0),Qt::AlignRight|Qt::AlignVCenter,
                       QStringLiteral("%1 × %2").arg(s.output.width()).arg(s.output.height()));
        }
        if (!s.status.isEmpty()) {
            p.setOpacity(1);
            const QRectF line(panel.left()+9,panel.bottom()-25,panel.width()-18,22);
            label(p,line,s.status,s.error?limit():leftSide());
        }
        p.restore();
    }
};
} // namespace direct
