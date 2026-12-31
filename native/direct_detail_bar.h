#pragma once
#include "direct_overlay.h"
#include "direct_fingers.h"
#include "direct_wardrobe.h"

namespace direct {

enum class DetailAction {
    None, Surface, Hand, Left, Right, Thumb, Index, Middle, Ring, Pinky,
    Curl, Spread, Fine, Mirror, Reset, Eyes, Camera, Forward, Pad,
    Wardrobe, All, Previous, Next, Piece0, Piece1, Piece2, Piece3, Piece4, Piece5,
    Physics, Contact, Indent, Simulate, Clear
};

struct DetailHud {
    using A=DetailAction;
    A hot=A::None,pressed=A::None;
    bool handOpen=false,eyesOpen=false,physicsOpen=false,wardrobeOpen=false;
    wardrobe::Items clothes;
    int firstItem=0;
    A preferred=A::Hand;
    bool contact=false,indent=false,busy=false;
    QString simulation;
    int side=0,digit=1;
    std::array<bool,2> hands{};
    std::array<bool,5> digits{};
    std::array<FingerValue,3> sliders{};
    bool gaze=false,mirror=false;
    QPointF point;

    static bool continuous(A a) { return (a>=A::Curl && a<=A::Fine) || a==A::Pad; }
    static bool piece(A a) { return a>=A::Piece0 && a<=A::Piece5; }
    int preferredHeight() const {
        if (preferred==A::Hand && handOpen) return 154;
        if (preferred==A::Eyes && eyesOpen) return 104;
        if (preferred==A::Physics && physicsOpen) return 60;
        if (preferred==A::Wardrobe && wardrobeOpen && !clothes.isEmpty()) return 30;
        return 0;
    }
    int studioReserve() const {
        // Explicitly reopening Studio takes priority until a section is requested.
        if (preferred==A::None) return 0;
        return 6+(clothes.isEmpty()?3:4)*28-2+preferredHeight();
    }
    bool enabled(A a) const {
        if (a==A::Left || a==A::Right) return hands[int(a)-int(A::Left)];
        if (a>=A::Thumb && a<=A::Pinky) return digits[int(a)-int(A::Thumb)];
        if (a>=A::Curl && a<=A::Fine) return sliders[int(a)-int(A::Curl)].enabled();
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
    QRectF hand,eyes,physics,wardrobe;
    int rows=0,page=0,pages=0;
    std::array<QRectF,int(A::Clear)+1> items{};
    QRectF &area(A a) { return items[int(a)]; }
    QRectF area(A a) const { return items[int(a)]; }
    QRectF track(A a) const { return area(a).adjusted(48,0,-44,0); }
    QRectF field() const { return area(A::Pad).adjusted(12,9,-12,-9); }
public:
    DetailBar(QSize size,QRectF studio,const DetailHud &d,bool actor) {
        const qreal bottom=size.height()-4;
        qreal x=studio.left(),w=studio.width(),y=studio.bottom()+6;
        const qreal space=bottom-y;
        if (studio.isEmpty() || space<26) return;
        const bool clothes=actor && !d.clothes.isEmpty();
        const bool showPhysics=!clothes || space>=54;
        const bool pose=actor && space>=(clothes?110:82);
        const int sections=(pose?2:0)+int(showPhysics)+int(clothes);
        const bool compact=space<sections*38-6+d.preferredHeight();
        const qreal h=compact?26:32,gap=compact?2:6;
        qreal room=space-sections*(h+gap)+gap;
        const bool stacked=showPhysics && w<244 && room>=30+std::max(60,d.preferredHeight());
        const qreal header=h+(stacked?30:0);
        if (stacked) room-=30;
        bool fingers=false,gaze=false,simulation=false;
        auto reserve=[&](A a) {
            if (a==A::Hand && pose && d.handOpen && room>=154) { fingers=true; room-=154; }
            if (a==A::Eyes && pose && d.eyesOpen && room>=104) { gaze=true; room-=104; }
            if (a==A::Physics && showPhysics && d.physicsOpen && room>=60) { simulation=true; room-=60; }
            if (a==A::Wardrobe && clothes && d.wardrobeOpen && room>=30) {
                rows=std::min({int(d.clothes.size()),int(A::Piece5)-int(A::Piece0)+1,int((room-4)/26)});
                pages=(int(d.clothes.size())+rows-1)/rows;
                page=std::clamp(d.firstItem/rows,0,pages-1);
                room-=rows*26+4;
            }
        };
        reserve(d.preferred);
        for (auto a:{A::Hand,A::Eyes,A::Physics,A::Wardrobe}) if (a!=d.preferred) reserve(a);
        qreal top=y+(pose?2*(h+gap):0)+(fingers?154:0)+(gaze?104:0);
        // Simulate is scene-wide. Keep it accessible with a prop selected.
        if (showPhysics) {
            physics={x,top,w,qreal(header+(simulation?60:0))};
            if (stacked) {
                area(A::Physics)={x,top,w,h};
                area(A::Contact)={x,top+h,w/2,30};
                area(A::Indent)={x+w/2,top+h,w/2,30};
            } else {
                const qreal side=w<244?78:80;
                area(A::Physics)={x,top,w-2*side,h};
                area(A::Contact)={x+w-2*side,top,side,h};
                area(A::Indent)={x+w-side,top,side,h};
            }
            if (simulation) {
                area(A::Simulate)={x+6,top+header+2,w/2-7,29};
                area(A::Clear)={x+w/2+1,top+header+2,w/2-7,29};
            }
            top=physics.bottom()+gap;
        }
        if (clothes) {
            const int visible=std::min(rows,int(d.clothes.size())-page*rows);
            wardrobe={x,top,w,h+(visible?visible*26+4:0)};
            area(A::Wardrobe)={x,top,w-(pages>1?150:74),h};
            area(A::All)={x+w-74,top,74,h};
            if (pages>1) {
                area(A::Previous)={x+w-150,top,23,h};
                area(A::Next)={x+w-97,top,23,h};
            }
            for (int i=0;i<visible;++i)
                area(A(int(A::Piece0)+i))={x+6,top+h+2+i*26,w-12,26};
        }
        if (!pose) return;
        hand={x,y,w,h+(fingers?154:0)};
        area(A::Hand)={x,y,w-112,h};
        area(A::Left)={x+w-112,y+(h-26)/2,53,26};
        area(A::Right)={x+w-59,y+(h-26)/2,53,26};
        if (handExpanded()) {
            const qreal step=(w-12)/5;
            for (int i=0;i<5;++i) area(A(int(A::Thumb)+i))={x+6+step*i,y+h+2,step,28};
            for (int i=0;i<3;++i) area(A(int(A::Curl)+i))={x+6,y+h+32+28*i,w-12,28};
            area(A::Mirror)={x+6,y+h+119,w-101,29};
            area(A::Reset)={x+w-92,y+h+119,86,29};
        }
        y=hand.bottom()+gap;
        eyes={x,y,w,h+(gaze?104:0)};
        area(A::Eyes)={x,y,w-142,h};
        area(A::Camera)={x+w-142,y+(h-26)/2,86,26};
        area(A::Forward)={x+w-53,y+(h-26)/2,47,26};
        if (eyesExpanded()) area(A::Pad)={x+6,y+h+3,w-12,95};
    }
    bool handExpanded() const { return hand.height()>32; }
    bool eyesExpanded() const { return eyes.height()>32; }
    bool physicsExpanded() const { return !area(A::Simulate).isEmpty(); }
    bool wardrobeExpanded() const { return rows>0; }
    int itemIndex(A action) const { return page*rows+int(action)-int(A::Piece0); }
    int turnPage(bool next) const { return pages?(page+(next?1:pages-1))%pages*rows:0; }
    A hit(QPointF pt) const {
        if (!hand.contains(pt) && !eyes.contains(pt) && !physics.contains(pt) && !wardrobe.contains(pt))
            return A::None;
        for (int i=int(A::Hand);i<=int(A::Clear);++i) {
            const auto a=A(i);
            if (!items[i].contains(pt)) continue;
            if (a>=A::Curl && a<=A::Fine && !track(a).adjusted(-6,0,6,0).contains(pt))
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
        if (hand.isEmpty() && physics.isEmpty() && wardrobe.isEmpty()) return;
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
        if (!wardrobe.isEmpty()) {
            box(p,wardrobe);
            const int shown=int(std::count_if(d.clothes.begin(),d.clothes.end(),
                [](const auto &item){return item.shown;}));
            const bool all=shown==d.clothes.size();
            const auto count=QStringLiteral("%1/%2").arg(shown).arg(d.clothes.size());
            header(A::Wardrobe,pages>1?QStringLiteral("의상"):QStringLiteral("의상  ")+count,wardrobeExpanded());
            toggle(A::All,QStringLiteral("전체"),all,shown && !all);
            if (pages>1) {
                button(A::Previous,QStringLiteral("◀"));
                button(A::Next,QStringLiteral("▶"));
                const auto r=area(A::Previous);
                p.drawText(QRectF(r.right(),r.top(),30,r.height()),Qt::AlignCenter,
                           QStringLiteral("%1/%2").arg(page+1).arg(pages));
            }
            for (int i=0;i<rows;++i) {
                const auto a=A(int(A::Piece0)+i);
                if (area(a).isEmpty()) break;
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
        if (hand.isEmpty()) { p.restore(); return; }
        box(p,hand);
        box(p,eyes);
        header(A::Hand,QStringLiteral("손가락"),handExpanded());
        fill(area(A::Left).united(area(A::Right)),well);
        button(A::Left,QStringLiteral("왼손"),!d.side);
        button(A::Right,QStringLiteral("오른손"),d.side);
        if (handExpanded()) {
            fill(area(A::Thumb).united(area(A::Pinky)),well);
            const QString names[]={QStringLiteral("엄지"),QStringLiteral("검지"),QStringLiteral("중지"),
                                   QStringLiteral("약지"),QStringLiteral("새끼")};
            for (int i=0;i<5;++i) button(A(int(A::Thumb)+i),names[i],d.digit==i);
            const QString titles[]={QStringLiteral("굽힘"),QStringLiteral("벌림"),
                                    d.digit?QStringLiteral("끝마디"):QStringLiteral("맞섬")};
            for (int i=0;i<3;++i) {
                const auto a=A(int(A::Curl)+i);
                const auto r=area(a),line=track(a);
                const auto &v=d.sliders[i];
                const bool active=d.pressed==a || d.hot==a;
                if (!v.enabled()) p.setOpacity(.42);
                label(p,r.adjusted(4,0,0,0),titles[i],active?text():muted());
                const qreal y=line.center().y();
                auto at=[&](float value){return line.left()+line.width()*v.unit(value);};
                p.setPen(QPen(border(),3,Qt::SolidLine,Qt::RoundCap));
                p.drawLine(line.left(),y,line.right(),y);
                if (v.enabled()) {
                    const qreal x0=at(0),x=at(v.value);
                    p.setPen(QPen(muted(),1));
                    p.drawLine(QPointF(x0,y-4),QPointF(x0,y+4));
                    p.setPen(QPen(ink,3,Qt::SolidLine,Qt::RoundCap));
                    p.drawLine(QPointF(x0,y),QPointF(x,y));
                    p.setPen(Qt::NoPen);
                    p.setBrush(active?text():ink);
                    const qreal knob=active?5:4;
                    p.drawEllipse(QPointF(x,y),knob,knob);
                }
                p.setFont(font());
                p.setPen(text());
                p.drawText(r.adjusted(0,0,-3,0),Qt::AlignRight|Qt::AlignVCenter,
                    v.enabled()?QString::number(qRound(v.value))+(i?QStringLiteral("°"):QStringLiteral("%"))
                               :QStringLiteral("—"));
                p.setOpacity(1);
            }
            button(A::Mirror,QStringLiteral("반대 손에 복사"),false,true);
            button(A::Reset,QStringLiteral("손 초기화"),false,true);
        }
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
