#pragma once
#include "direct_overlay.h"
#include "direct_expression.h"
#include "direct_fingers.h"
#include "direct_poses.h"
#include "direct_wardrobe.h"

namespace direct {

enum class DetailAction {
    None, Surface, Hand, Left, Right, Thumb, Index, Middle, Ring, Pinky,
    Curl, Spread, Fine, Mirror, Reset, Eyes, Camera, Forward, Pad,
    Face, ResetFace, Smile, Jaw, Blink, Brows,
    Wardrobe, All, Previous, Next, Piece0, Piece1, Piece2, Piece3, Piece4, Piece5,
    Poses, Save, PrevPose, NextPose, Load0, Load1, Load2, Load3, Load4, Load5,
    Delete0, Delete1, Delete2, Delete3, Delete4, Delete5,
    Physics, Contact, Indent, Simulate, Clear, Count
};

struct DetailHud {
    using A=DetailAction;
    A hot=A::None,pressed=A::None;
    bool handOpen=false,eyesOpen=false,faceOpen=false,physicsOpen=false,wardrobeOpen=false,posesOpen=false;
    wardrobe::Items clothes;
    QVector<poses::Entry> saved;
    QString deleting;
    int firstItem=0,firstPose=0;
    A preferred=A::Hand;
    bool contact=false,indent=false,busy=false;
    QString simulation;
    int side=0,digit=1;
    std::array<bool,2> hands{};
    std::array<bool,5> digits{};
    std::array<FingerValue,3> sliders{};
    Expressions::Values face{};
    bool gaze=false,mirror=false;
    QPointF point;

    static bool expression(A a) { return a>=A::Smile && a<=A::Brows; }
    static int part(A a) { return int(a)-int(A::Smile); }
    static bool slider(A a) { return (a>=A::Curl && a<=A::Fine) || expression(a); }
    static bool continuous(A a) { return slider(a) || a==A::Pad; }
    static bool piece(A a) { return a>=A::Piece0 && a<=A::Piece5; }
    static bool load(A a) { return a>=A::Load0 && a<=A::Load5; }
    static bool erase(A a) { return a>=A::Delete0 && a<=A::Delete5; }
    QString poseLabel(int index) const {
        const auto &entry=saved[index];
        // Keep normal rows short. Distinguish rapid saves even across pages.
        if ((index>0 && saved[index-1].label==entry.label)
            || (index+1<saved.size() && saved[index+1].label==entry.label))
            return entry.label+QDateTime::fromString(entry.timestamp,Qt::ISODateWithMs).toString(".zzz");
        return entry.label;
    }
    static constexpr std::array sections={A::Hand,A::Eyes,A::Face,A::Physics,A::Wardrobe,A::Poses};
    bool present(A a,bool actor) const {
        return a==A::Physics || (actor && (a!=A::Wardrobe || !clothes.isEmpty()));
    }
    int headers(bool actor) const {
        return int(std::count_if(sections.begin(),sections.end(),[&](A a){return present(a,actor);}));
    }
    int bodyHeight(A a) const {
        if (a==A::Hand && handOpen) return 154;
        if (a==A::Eyes && eyesOpen) return 104;
        if (a==A::Face && faceOpen) return 4+26*Expressions::Count;
        if (a==A::Physics && physicsOpen) return 60;
        if (a==A::Wardrobe && wardrobeOpen && !clothes.isEmpty()) return 30;
        if (a==A::Poses && posesOpen) return 30;
        return 0;
    }
    int studioReserve() const {
        // Explicitly reopening Studio takes priority until a section is requested.
        if (preferred==A::None) return 0;
        return 6+headers(true)*28-2+bodyHeight(preferred);
    }
    bool enabled(A a) const {
        if (a==A::Left || a==A::Right) return hands[int(a)-int(A::Left)];
        if (a>=A::Thumb && a<=A::Pinky) return digits[int(a)-int(A::Thumb)];
        if (a>=A::Curl && a<=A::Fine) return sliders[int(a)-int(A::Curl)].enabled();
        if (expression(a)) return face[part(a)].has_value();
        if (a==A::ResetFace)
            return std::any_of(face.begin(),face.end(),[](const auto &v){return v.has_value();});
        if (a==A::Mirror) return mirror;
        if (a==A::Camera || a==A::Forward || a==A::Pad) return gaze;
        if (a==A::Reset) return hands[side];
        return true;
    }
};

// Use the same rectangles for drawing and input, even as the Studio folds.
// On a short viewport the last section requested gets the available space.
class DetailBar {
    using A=DetailAction;
    struct Page {
        int rows=0,page=0,pages=0,visible=0;
        void fit(int count,int first,qreal &room) {
            // An empty list still has a single line of explanatory text.
            rows=std::min({std::max(1,count),6,int((room-4)/26)});
            pages=std::max(1,(count+rows-1)/rows);
            page=std::clamp(first/rows,0,pages-1);
            visible=std::min(rows,count-page*rows);
            room-=rows*26+4;
        }
        int turn(bool next) const { return pages?(page+(next?1:pages-1))%pages*rows:0; }
        int first() const { return page*rows; }
    };
    Page garments,snapshots;
    QRectF hand,eyes,face,physics,wardrobe,poses;
    std::array<QRectF,int(A::Count)> items{};
    QRectF &area(A a) { return items[int(a)]; }
    QRectF area(A a) const { return items[int(a)]; }
    QRectF track(A a) const { return area(a).adjusted(DetailHud::expression(a)?66:48,0,-44,0); }
    QRectF field() const { return area(A::Pad).adjusted(12,9,-12,-9); }
public:
    DetailBar(QSize size,QRectF studio,const DetailHud &d,bool actor) {
        const qreal bottom=size.height()-4;
        qreal x=studio.left(),w=studio.width(),y=studio.bottom()+6;
        const qreal space=bottom-y;
        if (studio.isEmpty() || space<26) return;
        const int preferred=d.present(d.preferred,actor)?d.bodyHeight(d.preferred):0;
        const bool compact=space<d.headers(actor)*38-6+preferred;
        const qreal h=compact?26:32,gap=compact?2:6;
        const bool tightHand=d.preferred==A::Hand && space<h+preferred;
        const int need=tightHand?146:preferred;
        // Even after folding Studio, a short viewport may not fit all the
        // headers beside the requested body. Folding it reveals them again.
        qreal room=space+gap;
        std::array<bool,int(A::Count)> visible{};
        auto show=[&](A a) {
            if (visible[int(a)] || !d.present(a,actor) || room<h+gap) return;
            visible[int(a)]=true;
            room-=h+gap;
        };
        const bool priority=need && need+h<=space;
        if (priority) {
            show(d.preferred);
            room-=need;
        }
        for (auto a:{A::Poses,A::Physics,A::Wardrobe,A::Face,A::Hand,A::Eyes}) show(a);
        if (priority) room+=need;
        const bool stacked=visible[int(A::Physics)] && w<244 && room>=30+std::max(60,need);
        if (stacked) room-=30;
        std::array<int,int(A::Count)> body{};
        auto reserve=[&](A a) {
            const int height=a==A::Hand && tightHand?need:d.bodyHeight(a);
            if (!visible[int(a)] || !height || room<height) return;
            if (a==A::Wardrobe) garments.fit(int(d.clothes.size()),d.firstItem,room);
            else if (a==A::Poses) snapshots.fit(int(d.saved.size()),d.firstPose,room);
            else room-=height;
            body[int(a)]=height;
        };
        reserve(d.preferred);
        for (auto a:d.sections) if (a!=d.preferred) reserve(a);

        if (visible[int(A::Hand)]) {
            hand={x,y,w,h+body[int(A::Hand)]};
            area(A::Hand)={x,y,w-112,h};
            area(A::Left)={x+w-112,y+(h-26)/2,53,26};
            area(A::Right)={x+w-59,y+(h-26)/2,53,26};
            if (handExpanded()) {
                const qreal step=(w-12)/5;
                for (int i=0;i<5;++i) area(A(int(A::Thumb)+i))={x+6+step*i,y+h+2,step,28};
                for (int i=0;i<3;++i) area(A(int(A::Curl)+i))={x+6,y+h+32+28*i,w-12,28};
                const qreal top=y+h+(tightHand?116:119),bh=tightHand?26:29;
                area(A::Mirror)={x+6,top,w-101,bh};
                area(A::Reset)={x+w-92,top,86,bh};
            }
            y=hand.bottom()+gap;
        }
        if (visible[int(A::Eyes)]) {
            eyes={x,y,w,h+body[int(A::Eyes)]};
            area(A::Eyes)={x,y,w-142,h};
            area(A::Camera)={x+w-142,y+(h-26)/2,86,26};
            area(A::Forward)={x+w-53,y+(h-26)/2,47,26};
            if (eyesExpanded()) area(A::Pad)={x+6,y+h+3,w-12,95};
            y=eyes.bottom()+gap;
        }
        if (visible[int(A::Face)]) {
            face={x,y,w,h+body[int(A::Face)]};
            area(A::Face)={x,y,w-70,h};
            area(A::ResetFace)={x+w-70,y+(h-26)/2,64,26};
            if (faceExpanded()) for (int i=0;i<Expressions::Count;++i)
                area(A(int(A::Smile)+i))={x+6,y+h+2+26*i,w-12,26};
            y=face.bottom()+gap;
        }
        // Simulate is scene-wide. Keep it accessible with a prop selected.
        if (visible[int(A::Physics)]) {
            const qreal header=h+(stacked?30:0);
            physics={x,y,w,header+body[int(A::Physics)]};
            if (stacked) {
                area(A::Physics)={x,y,w,h};
                area(A::Contact)={x,y+h,w/2,30};
                area(A::Indent)={x+w/2,y+h,w/2,30};
            } else {
                const qreal side=w<244?78:80;
                area(A::Physics)={x,y,w-2*side,h};
                area(A::Contact)={x+w-2*side,y,side,h};
                area(A::Indent)={x+w-side,y,side,h};
            }
            if (body[int(A::Physics)]) {
                area(A::Simulate)={x+6,y+header+2,w/2-7,29};
                area(A::Clear)={x+w/2+1,y+header+2,w/2-7,29};
            }
            y=physics.bottom()+gap;
        }
        auto list=[&](const Page &page,A fold,A quick,A prev,A next,qreal buttonWidth) {
            const qreal right=x+w-buttonWidth,nav=page.pages>1?150-buttonWidth:0;
            area(fold)={x,y,right-x-nav,h};
            area(quick)={right,y,buttonWidth,h};
            if (nav) {
                area(prev)={right-nav,y,23,h};
                area(next)={right-23,y,23,h};
            }
            return QRectF(x,y,w,h+(page.rows?std::max(1,page.visible)*26+4:0));
        };
        if (visible[int(A::Wardrobe)]) {
            wardrobe=list(garments,A::Wardrobe,A::All,A::Previous,A::Next,74);
            for (int i=0;i<garments.visible;++i)
                area(A(int(A::Piece0)+i))={x+6,y+h+2+i*26,w-12,26};
            y=wardrobe.bottom()+gap;
        }
        if (visible[int(A::Poses)]) {
            poses=list(snapshots,A::Poses,A::Save,A::PrevPose,A::NextPose,54);
            for (int i=0;i<snapshots.visible;++i) {
                area(A(int(A::Load0)+i))={x+6,y+h+2+i*26,w-60,26};
                area(A(int(A::Delete0)+i))={x+w-50,y+h+2+i*26,44,26};
            }
        }
    }
    bool handExpanded() const { return hand.height()>32; }
    bool eyesExpanded() const { return eyes.height()>32; }
    bool faceExpanded() const { return face.height()>32; }
    bool physicsExpanded() const { return !area(A::Simulate).isEmpty(); }
    bool wardrobeExpanded() const { return garments.rows>0; }
    bool posesExpanded() const { return snapshots.rows>0; }
    int itemIndex(A action) const { return garments.first()+int(action)-int(A::Piece0); }
    int poseIndex(A action) const {
        return snapshots.first()+int(action)-int(DetailHud::erase(action)?A::Delete0:A::Load0);
    }
    int turnPage(bool next) const { return garments.turn(next); }
    int turnPoses(bool next) const { return snapshots.turn(next); }
    A hit(QPointF pt) const {
        if (!hand.contains(pt) && !eyes.contains(pt) && !face.contains(pt) && !physics.contains(pt)
            && !wardrobe.contains(pt) && !poses.contains(pt))
            return A::None;
        for (int i=int(A::Hand);i<int(A::Count);++i) {
            const auto a=A(i);
            if (!items[i].contains(pt)) continue;
            if (DetailHud::slider(a) && !track(a).adjusted(-6,0,6,0).contains(pt))
                return A::Surface;
            return a;
        }
        return A::Surface;
    }
    QPointF input(A a,QPointF pt) const {
        if (a==A::Pad) {
            const auto pad=field();
            const auto d=pt-pad.center();
            return {2*d.x()/pad.width(),2*d.y()/pad.height()};
        }
        const auto bar=track(a);
        return {std::clamp((pt.x()-bar.left())/bar.width(),0.,1.),0};
    }
    void paint(QPainter &p,const DetailHud &d) const {
        if (hand.isEmpty() && eyes.isEmpty() && face.isEmpty() && physics.isEmpty()
            && wardrobe.isEmpty() && poses.isEmpty()) return;
        using namespace detail;
        p.save();
        p.setRenderHints(QPainter::Antialiasing|QPainter::TextAntialiasing);
        const auto ink=d.side?rightSide():leftSide();
        const QColor well(9,14,20,160),tile(44,56,68);
        auto fill=[&](QRectF r,QColor color) {
            p.setPen(Qt::NoPen);
            p.setBrush(color);
            p.drawRoundedRect(r,3,3);
        };
        auto header=[&](A a,QString title,bool open) {
            const auto r=area(a);
            if (d.hot==a) fill(r.adjusted(2,2,-2,-2),tile);
            const auto c=r.center()-QPointF(r.width()*.5-14,0);
            p.setPen(QPen(muted(),1.6,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
            QPolygonF arrow;
            if (open) arrow<<c+QPointF(-4,-2)<<c+QPointF(0,2)<<c+QPointF(4,-2);
            else arrow<<c+QPointF(-2,-4)<<c+QPointF(2,0)<<c+QPointF(-2,4);
            p.drawPolyline(arrow);
            label(p,r.adjusted(a==A::Physics?22:26,0,0,0),title,text(),true);
        };
        auto button=[&](A a,const QString &title,bool selected=false,bool raised=false) {
            const bool hot=d.hot==a && d.enabled(a);
            const auto r=area(a);
            if (!d.enabled(a)) p.setOpacity(.42);
            if (selected || hot || raised) {
                auto color=selected?(d.side?QColor(83,63,39):QColor(42,75,78)):tile;
                if (hot) color=color.lighter(d.pressed==a?155:128);
                fill(r.adjusted(1,1,-1,-1),color);
            }
            p.setFont(font(selected));
            p.setPen(selected?ink:hot || raised?text():muted());
            p.drawText(r,Qt::AlignCenter,title);
            p.setOpacity(1);
        };
        auto toggle=[&](A action,const QString &title,bool on,bool mixed=false) {
            const auto r=area(action);
            const bool compact=r.width()<80;
            if (d.hot==action) fill(r.adjusted(1,2,-1,-2),tile);
            const auto c=QPointF(r.right()-(compact?12:15),r.center().y());
            const auto color=mixed?rightSide():on?leftSide():muted();
            label(p,r.adjusted(r.width()>90?10:2,0,compact?-22:-24,0),title,color,on);
            p.setPen(Qt::NoPen);
            p.setBrush(on || mixed?color:QColor(88,102,117));
            p.drawRoundedRect(QRectF(c.x()-9,c.y()-5,18,10),5,5);
            p.setBrush(on || mixed?surface():text());
            p.drawEllipse(c+QPointF(mixed?0:on?4:-4,0),3.5,3.5);
        };
        auto pager=[&](const Page &page,A prev,A next) {
            if (page.pages<=1) return;
            button(prev,QStringLiteral("◀"));
            button(next,QStringLiteral("▶"));
            const auto r=area(prev);
            const QRectF count(r.right(),r.top(),area(next).left()-r.right(),r.height());
            const auto value=QStringLiteral("%1/%2").arg(page.page+1).arg(page.pages);
            p.drawText(count,Qt::AlignCenter,QFontMetricsF(p.font()).elidedText(value,Qt::ElideRight,count.width()));
        };
        if (!poses.isEmpty()) {
            box(p,poses);
            header(A::Poses,QStringLiteral("포즈"),posesExpanded());
            button(A::Save,QStringLiteral("저장"),false,true);
            pager(snapshots,A::PrevPose,A::NextPose);
            if (posesExpanded() && d.saved.isEmpty())
                label(p,poses.adjusted(12,area(A::Poses).height(),-6,-2),QStringLiteral("저장한 포즈 없음"),muted());
            for (int i=0;i<snapshots.visible;++i) {
                const auto load=A(int(A::Load0)+i),erase=A(int(A::Delete0)+i);
                const auto index=poseIndex(load);
                const auto r=area(load);
                const bool confirm=d.deleting==d.saved[index].file;
                if (d.hot==load) fill(r.adjusted(0,1,0,-1),tile);
                p.setFont(font());
                p.setPen(d.hot==load?leftSide():text());
                const auto line=r.adjusted(6,0,-4,0);
                p.drawText(line,Qt::AlignLeft|Qt::AlignVCenter,
                    QFontMetricsF(p.font()).elidedText(d.poseLabel(index),Qt::ElideMiddle,line.width()));
                if (confirm || d.hot==erase) fill(area(erase).adjusted(1,1,-1,-1),tile);
                p.setPen(confirm || d.hot==erase?limit():muted());
                p.drawText(area(erase),Qt::AlignCenter,confirm?QStringLiteral("확인"):QStringLiteral("삭제"));
            }
        }
        if (!wardrobe.isEmpty()) {
            box(p,wardrobe);
            const int shown=int(std::count_if(d.clothes.begin(),d.clothes.end(),
                [](const auto &item){return item.shown;}));
            const bool all=shown==d.clothes.size();
            const auto count=QStringLiteral("%1/%2").arg(shown).arg(d.clothes.size());
            header(A::Wardrobe,garments.pages>1?QStringLiteral("의상"):QStringLiteral("의상  ")+count,wardrobeExpanded());
            toggle(A::All,QStringLiteral("전체"),all,shown && !all);
            pager(garments,A::Previous,A::Next);
            for (int i=0;i<garments.visible;++i) {
                const auto a=A(int(A::Piece0)+i);
                const auto &item=d.clothes[itemIndex(a)];
                toggle(a,item.label,item.shown);
            }
        }
        if (!physics.isEmpty()) {
            box(p,physics);
            header(A::Physics,area(A::Physics).width()<84?QStringLiteral("물리"):QStringLiteral("물리 · 접촉"),physicsExpanded());
            toggle(A::Contact,QStringLiteral("표면 접촉"),d.contact);
            toggle(A::Indent,QStringLiteral("신체 눌림"),d.indent);
            if (physicsExpanded()) {
                button(A::Simulate,QStringLiteral("시뮬레이션 실행"),false,true);
                button(A::Clear,physics.width()>=232?QStringLiteral("시뮬레이션 초기화"):QStringLiteral("초기화"),false,true);
                label(p,physics.adjusted(10,physics.height()-27,-8,-4),d.simulation,d.busy?leftSide():muted());
            }
        }
        auto slider=[&](A a,const QString &title,float zero,float value,const QString &reading,QColor accent) {
            const auto r=area(a),line=track(a);
            const bool enabled=d.enabled(a),active=enabled && (d.pressed==a || d.hot==a);
            if (!enabled) p.setOpacity(.42);
            label(p,r.adjusted(4,0,0,0),title,active?text():muted());
            const qreal y=line.center().y();
            p.setPen(QPen(border(),3,Qt::SolidLine,Qt::RoundCap));
            p.drawLine(QPointF(line.left(),y),QPointF(line.right(),y));
            if (enabled) {
                const qreal x0=line.left()+line.width()*zero,x=line.left()+line.width()*value;
                p.setPen(QPen(muted(),1));
                p.drawLine(QPointF(x0,y-4),QPointF(x0,y+4));
                p.setPen(QPen(accent,3,Qt::SolidLine,Qt::RoundCap));
                p.drawLine(QPointF(x0,y),QPointF(x,y));
                p.setPen(Qt::NoPen);
                p.setBrush(active?text():accent);
                const qreal knob=active?5:4;
                p.drawEllipse(QPointF(x,y),knob,knob);
            }
            p.setFont(font());
            p.setPen(text());
            p.drawText(r.adjusted(0,0,-3,0),Qt::AlignRight|Qt::AlignVCenter,
                       enabled?reading:QStringLiteral("—"));
            p.setOpacity(1);
        };
        if (!face.isEmpty()) {
            box(p,face);
            header(A::Face,QStringLiteral("표정"),faceExpanded());
            button(A::ResetFace,QStringLiteral("초기화"),false,true);
            if (faceExpanded()) {
                const QString titles[]={QStringLiteral("미소"),QStringLiteral("입 벌림"),
                                        QStringLiteral("눈 감기"),QStringLiteral("눈썹 올림")};
                for (int i=0;i<Expressions::Count;++i) {
                    const float value=d.face[i].value_or(0);
                    slider(A(int(A::Smile)+i),titles[i],0,value,
                           QString::number(qRound(100*value))+QStringLiteral("%"),leftSide());
                }
            }
        }
        if (!hand.isEmpty()) {
            box(p,hand);
            header(A::Hand,QStringLiteral("손가락"),handExpanded());
            fill(area(A::Left).united(area(A::Right)),well);
            button(A::Left,QStringLiteral("왼손"),!d.side);
            button(A::Right,QStringLiteral("오른손"),d.side);
        }
        if (handExpanded()) {
            fill(area(A::Thumb).united(area(A::Pinky)),well);
            const QString names[]={QStringLiteral("엄지"),QStringLiteral("검지"),QStringLiteral("중지"),
                                   QStringLiteral("약지"),QStringLiteral("새끼")};
            for (int i=0;i<5;++i) button(A(int(A::Thumb)+i),names[i],d.digit==i);
            const QString titles[]={QStringLiteral("굽힘"),QStringLiteral("벌림"),
                                    d.digit?QStringLiteral("끝마디"):QStringLiteral("맞섬")};
            for (int i=0;i<3;++i) {
                const auto a=A(int(A::Curl)+i);
                const auto &v=d.sliders[i];
                slider(a,titles[i],v.unit(0),v.unit(v.value),
                       QString::number(qRound(v.value))+(i?QStringLiteral("°"):QStringLiteral("%")),ink);
            }
            button(A::Mirror,QStringLiteral("반대 손에 복사"),false,true);
            button(A::Reset,QStringLiteral("손 초기화"),false,true);
        }
        if (eyes.isEmpty()) { p.restore(); return; }
        box(p,eyes);
        header(A::Eyes,QStringLiteral("시선"),eyesExpanded());
        button(A::Camera,QStringLiteral("카메라 보기"),false,true);
        button(A::Forward,QStringLiteral("정면"),false,true);
        if (eyesExpanded()) {
            const auto pad=area(A::Pad),f=field();
            fill(pad,well);
            if (d.gaze) {
                const auto c=f.center();
                p.setPen(QPen(border(),1));
                p.setBrush(Qt::NoBrush);
                p.drawEllipse(f);
                p.drawLine(QPointF(c.x(),f.top()),QPointF(c.x(),f.bottom()));
                p.drawLine(QPointF(f.left(),c.y()),QPointF(f.right(),c.y()));
                auto xy=d.point/std::max(1.,std::hypot(d.point.x(),d.point.y()));
                const auto point=c+QPointF(xy.x()*f.width()/2,xy.y()*f.height()/2);
                p.setPen(QPen(leftSide(),1.5));
                p.drawLine(c,point);
                p.setBrush(leftSide());
                p.setPen(QPen(text(),d.hot==A::Pad || d.pressed==A::Pad?2:1));
                p.drawEllipse(point,5,5);
            } else {
                p.setFont(font());
                p.setPen(muted());
                p.drawText(pad,Qt::AlignCenter,QStringLiteral("눈 관절 확인"));
            }
        }
        p.restore();
    }
};
} // namespace direct
