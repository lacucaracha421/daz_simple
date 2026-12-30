#pragma once

// Viewport overlay for direct on-model posing: painting and hit testing only.
// All coordinates are viewport-local logical pixels. The host owns the window,
// input dispatch, projection and pose changes.

#include <QColor>
#include <QFont>
#include <QFontMetricsF>
#include <QLineF>
#include <QPainter>
#include <QPen>
#include <QPointF>
#include <QPolygonF>
#include <QRectF>
#include <QSize>
#include <QString>
#include <QVector>
#include <QtMath>
#include <QStringList>
#include <array>

namespace direct {

// Ids: 0/1 wrist, 2/3 ankle, 4/5 elbow, 6/7 knee. Even is the character's left.
// Central ids have no side: 8 torso, 9 head, 10 hip.
struct Marker {
    QPointF point;
    int id;
};

struct Hud {
    QVector<Marker> markers;
    QString actor;
    int hovered = -1;
    int dragging = -1;
    bool enabled = true;
    bool limited = false;
    bool rotating = false, shaping = false, fine = false;
    bool figure = false;
    bool hasHip = false;
    unsigned pins = 0x0c;
    QString message, readout, contact;
    QPointF contactPoint;
    std::array<QPointF,3> axes{};
    bool showAxes=false;
};

namespace detail {

constexpr qreal kPickRadius = 15.0;
constexpr qreal kMargin = 12.0;
constexpr qreal kPad = 9.0;
constexpr qreal kLine = 18.0;

// Neutral surfaces and the left accent match ui/panel.h.
inline QColor surface() { return QColor(20, 26, 33, 214); }
inline QColor border() { return QColor(72, 88, 105, 220); }
inline QColor text() { return QColor(230, 237, 243); }
inline QColor muted() { return QColor(166, 179, 192); }
inline QColor leftSide() { return QColor(104, 205, 194); }
inline QColor rightSide() { return QColor(242, 184, 92); }
inline QColor center() { return QColor(244, 247, 250); }
inline QColor limit() { return QColor(255, 112, 104); }

inline bool validId(int id) { return id >= 0 && id <= 10; }
inline bool isEndpoint(int id) { return id >= 0 && id <= 3; }
inline bool isCentral(int id) { return id >= 8 && id <= 10; }
inline bool isHip(int id) { return id == 10; }
inline bool isLeft(int id) { return id % 2 == 0; }
inline bool usable(const Marker &m) {
    return validId(m.id) && qIsFinite(m.point.x()) && qIsFinite(m.point.y());
}

inline QString name(int id) {
    switch (id) {
    case 0: return QStringLiteral("왼 손목");
    case 1: return QStringLiteral("오른 손목");
    case 2: return QStringLiteral("왼 발목");
    case 3: return QStringLiteral("오른 발목");
    case 4: return QStringLiteral("왼 팔꿈치");
    case 5: return QStringLiteral("오른 팔꿈치");
    case 6: return QStringLiteral("왼 무릎");
    case 7: return QStringLiteral("오른 무릎");
    case 8: return QStringLiteral("몸통");
    case 9: return QStringLiteral("머리");
    case 10: return QStringLiteral("골반");
    default: return QString();
    }
}

inline QFont font(bool strong = false) {
    QFont f(QStringLiteral("Malgun Gothic"));
    f.setPixelSize(12);
    f.setWeight(strong ? QFont::DemiBold : QFont::Normal);
    return f;
}

inline void box(QPainter &p, const QRectF &r) {
    p.setPen(QPen(border(), 1.0));
    p.setBrush(surface());
    p.drawRoundedRect(r.adjusted(0.5, 0.5, -0.5, -0.5), 4.0, 4.0);
}

inline void label(QPainter &p, const QRectF &r, const QString &value,
                  const QColor &color, bool strong = false) {
    const QFont f = font(strong);
    p.setFont(f);
    p.setPen(color);
    p.drawText(r, int(Qt::AlignLeft | Qt::AlignVCenter) | int(Qt::TextSingleLine),
               QFontMetricsF(f).elidedText(value, Qt::ElideRight, r.width()));
}

inline void shape(QPainter &p, int id, const QPointF &c, qreal r) {
    if (isEndpoint(id)) {
        p.drawRect(QRectF(c.x() - r, c.y() - r, 2.0 * r, 2.0 * r));
        return;
    }
    const qreal d = r * 1.3; // Similar visual area to the square.
    QPolygonF diamond;
    diamond << QPointF(c.x(), c.y() - d) << QPointF(c.x() + d, c.y())
            << QPointF(c.x(), c.y() + d) << QPointF(c.x() - d, c.y());
    p.drawPolygon(diamond);
}

// Open ring: the interior stays almost clear, even while dragging, to show the face.
// The hip adds an inner ring and a slightly wider outer one.
inline void ring(QPainter &p, const QPointF &c, bool active, const QColor &color, bool twin) {
    const qreal r = (active ? 8.0 : 6.5) + (twin ? 1.0 : 0.0);
    const qreal inner = active ? 4.0 : 3.2;
    p.setBrush(Qt::NoBrush);
    if (active) {
        QColor glow = color;
        glow.setAlpha(100);
        p.setPen(QPen(glow, 3.0));
        p.drawEllipse(c, r + 3.5, r + 3.5);
    }
    p.setPen(QPen(QColor(8, 12, 16, 200), active ? 5.0 : 4.0));
    p.drawEllipse(c, r, r);
    if (twin)
        p.drawEllipse(c, inner, inner);
    QColor fill = color;
    fill.setAlpha(active ? 50 : 26);
    p.setPen(QPen(color, active ? 2.0 : 1.6));
    p.setBrush(fill);
    p.drawEllipse(c, r, r);
    if (twin) {
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(c, inner, inner);
    }
}

inline void marker(QPainter &p, const Marker &m, const Hud &hud) {
    const bool dragged = m.id == hud.dragging;
    const bool active = dragged || (hud.dragging < 0 && m.id == hud.hovered);
    if (isCentral(m.id)) {
        p.save();
        if (hud.dragging >= 0 && !dragged)
            p.setOpacity(p.opacity() * 0.35);
        ring(p, m.point, active, dragged && hud.limited ? limit() : center(),
             isHip(m.id));
        p.restore();
        return;
    }
    const QColor side = isLeft(m.id) ? leftSide() : rightSide();
    const QColor color = dragged && hud.limited ? limit() : side;
    const bool pinned=(hud.pins & (1u<<m.id))!=0;
    const qreal r = (isEndpoint(m.id) ? 5.5 : 4.5) + (active ? 1.5 : 0.0);

    p.save();
    if (hud.dragging >= 0 && !dragged)
        p.setOpacity(p.opacity() * 0.35);

    // The dark outer stroke keeps the outline readable on skin and light scenes.
    QPen halo(QColor(8, 12, 16, 190), active ? 5.0 : 4.0);
    halo.setJoinStyle(Qt::MiterJoin);
    p.setPen(halo);
    p.setBrush(Qt::NoBrush);
    shape(p, m.id, m.point, r);

    QColor fill = active ? color : QColor(8, 12, 16);
    fill.setAlpha(dragged ? 235 : active ? 120 : 80);
    QPen outline(dragged ? text() : color, active ? 2.0 : 1.6);
    outline.setJoinStyle(Qt::MiterJoin);
    p.setPen(outline);
    p.setBrush(fill);
    shape(p, m.id, m.point, r);

    if (pinned) {
        // A small padlock distinguishes an anchor even without colour.
        const auto c=m.point+QPointF(10,-9);
        p.setPen(QPen(QColor(8,12,16),4));
        p.drawRoundedRect(QRectF(c.x()-2.5,c.y()-4,5,6),2.5,2.5);
        p.setPen(QPen(color,1.6));
        p.drawRoundedRect(QRectF(c.x()-2.5,c.y()-4,5,6),2.5,2.5);
        p.setPen(QPen(QColor(8,12,16),1.5));
        p.setBrush(color);
        p.drawRoundedRect(QRectF(c.x()-4.5,c.y(),9,7),1.5,1.5);
    }

    // A centre dot marks the right side without relying on color alone.
    if (!isLeft(m.id)) {
        p.setPen(Qt::NoPen);
        p.setBrush(dragged ? QColor(8, 12, 16) : active ? text() : color);
        p.drawEllipse(m.point, 1.6, 1.6);
    }
    p.restore();
}

// Short label beside the active handle, kept inside the viewport.
inline void tag(QPainter &p, const QSize &size, const QPointF &c,
                const QString &value, const QColor &color) {
    const qreal w = qCeil(QFontMetricsF(font(true)).horizontalAdvance(value)) + 14.0;
    const qreal h = 22.0;
    if (w + 8.0 > size.width() || h + 8.0 > size.height())
        return;
    qreal x = c.x() + 16.0;
    if (x + w > size.width() - 4.0)
        x = c.x() - 16.0 - w;
    x = qBound(qreal(4.0), x, size.width() - w - 4.0);
    const qreal y = qBound(qreal(4.0), c.y() - h - 8.0, size.height() - h - 4.0);
    const QRectF r(qRound(x), qRound(y), w, h);
    box(p, r);
    label(p, r.adjusted(7.0, 0.0, -6.0, 0.0), value, color, true);
}

inline QString centralDrag(int id) {
    return id == 8 ? QStringLiteral("좌우 기울기 · 상하 앞뒤 굽힘")
                   : QStringLiteral("좌우 돌리기 · 상하 끄덕임");
}

inline QString centralWheel(int id) {
    return id == 8 ? QStringLiteral("휠 비틀기") : QStringLiteral("휠 옆으로 기울기");
}

inline QRectF modeArea(const QRectF &toggle,const QSize &size) {
    if (size.width()<272) return {};
    return {toggle.right()+6,toggle.top(),112,toggle.height()};
}
inline void modeSwitch(QPainter &p,const QRectF &area,bool figure) {
    if (area.isEmpty()) return;
    box(p,area);
    for (int i=0;i<2;++i) {
        QRectF item(area.x()+area.width()*.5*i,area.y(),area.width()*.5,area.height());
        const bool on=figure==bool(i);
        if (on) {
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(52,76,84));
            p.drawRoundedRect(item.adjusted(2,2,-2,-2),3,3);
        }
        p.setPen(on?text():muted());
        p.setFont(font(on));
        p.drawText(item,Qt::AlignCenter,i?QStringLiteral("전체"):QStringLiteral("골반"));
    }
}
inline QString pinSummary(const Hud &hud) {
    if (hud.figure) return QStringLiteral("이중 원으로 인물 전체 이동");
    QStringList parts;
    for (int i=0;i<8;++i) {
        if (!(hud.pins & (1u<<i))) continue;
        auto part=name(i).remove(' ');
        if (i<4) part.chop(1);
        parts<<part;
    }
    if (parts.isEmpty()) return QStringLiteral("고정 없음");
    return QStringLiteral("고정  ")+parts.join(QStringLiteral(" · "));
}
inline void axes(QPainter &p,const Hud &hud,const QPointF &center) {
    if (!hud.showAxes) return;
    p.save();
    p.setPen(QPen(QColor(240,245,250,110),1,Qt::DashLine));
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(center,31,31);
    const QColor colors[]={QColor(255,129,117),QColor(154,228,144),QColor(121,185,255)};
    for (int i=0;i<3;++i) {
        const auto end=hud.axes[i];
        if (QLineF(center,end).length()<5) continue;
        p.setPen(QPen(QColor(8,12,16,180),4));
        p.drawLine(center,end);
        p.setPen(QPen(colors[i],2));
        p.drawLine(center,end);
        p.setBrush(colors[i]);
        p.drawEllipse(end,2,2);
    }
    p.restore();
}

inline void info(QPainter &p,const QSize &size,const QRectF &toggle,const Hud &hud) {
    QString title=hud.actor, hint, extra;
    const int id=hud.dragging>=0?hud.dragging:hud.hovered;
    if (hud.actor.isEmpty()) hint=QStringLiteral("조작할 인물 선택");
    else if (hud.markers.isEmpty()) hint=QStringLiteral("화면 안에 조작점 없음");
    else if (hud.dragging>=0) {
        title+=QStringLiteral(" · ")+(isHip(id)&&hud.figure?QStringLiteral("인물 전체"):name(id));
        if (!hud.contact.isEmpty()) title+=QStringLiteral(" · ")+hud.contact;
        if (hud.fine) title+=QStringLiteral(" · 미세 조절");
        if (hud.shaping) hint=QStringLiteral("상하 손가락 굽힘 · 좌우 벌리기");
        else if (hud.rotating && id<8 && !isEndpoint(id))
            hint=QStringLiteral("상하 굽힘 · Esc 취소");
        else if (hud.rotating && isHip(id) && !hud.figure)
            hint=QStringLiteral("앞뒤·좌우 기울기 · 휠 비틀기");
        else if (hud.rotating) hint=QStringLiteral("상하·좌우 회전 · 휠 화면 축 회전");
        else if (isHip(id) || isEndpoint(id)) hint=QStringLiteral("휠 깊이 · Ctrl 미세 조절 · Esc 취소");
        else if (isCentral(id)) hint=centralWheel(id)+QStringLiteral(" · Esc 취소");
        else hint=QStringLiteral("굽힘 방향 · Esc 취소");
        extra=hud.readout;
    } else if (isHip(id)) {
        hint=hud.figure?QStringLiteral("인물 전체 이동 · 관절 고정 무시"):pinSummary(hud);
        extra=QStringLiteral("Shift 회전 · 우클릭 옵션");
    } else if (isCentral(id)) {
        hint=centralDrag(id);
        extra=centralWheel(id);
    } else if (validId(id)) {
        hint=isEndpoint(id)?QStringLiteral("이동 · Shift 회전 · 우클릭 옵션")
                           :QStringLiteral("방향 · Shift 굽힘 · 우클릭 옵션");
        extra=(hud.pins & (1u<<id))?QStringLiteral("Ctrl+클릭 해제"):QStringLiteral("Ctrl+클릭 고정");
        if (id<2) extra+=QStringLiteral(" · Ctrl+Shift 손가락");
    } else {
        hint=QStringLiteral("빈 곳  왼쪽 회전 · 오른쪽/가운데 이동");
        extra=pinSummary(hud);
    }
    if (!hud.message.isEmpty() && hud.dragging<0) extra=hud.message;
    const QRectF mode=modeArea(toggle,size);
    if (!mode.isEmpty() && hud.hasHip) modeSwitch(p,mode,hud.figure);
    const qreal width=qMin(qreal(244),size.width()-2*toggle.left());
    const QRectF panel(toggle.left(),toggle.bottom()+6,width,(title.isEmpty()?1:3)*kLine+10);
    if (width<60 || panel.bottom()>size.height()-4) return;
    box(p,panel);
    QRectF line(panel.left()+kPad,panel.top()+5,panel.width()-2*kPad,kLine);
    if (!title.isEmpty()) {
        label(p,line,title,text(),true);
        line.translate(0,kLine);
    }
    label(p,line,hud.limited?QStringLiteral("가동 한계 · Esc 취소"):hint,hud.limited?limit():text());
    if (!extra.isEmpty()) label(p,line.translated(0,kLine),extra,muted());
}

inline void toggle(QPainter &p, const QRectF &r, bool enabled) {
    if (r.isEmpty())
        return;
    box(p, r);
    const QRectF track(r.left() + kPad, r.center().y() - 6.0, 22.0, 12.0);
    p.setPen(Qt::NoPen);
    p.setBrush(enabled ? leftSide() : QColor(88, 102, 117));
    p.drawRoundedRect(track, 6.0, 6.0);
    p.setBrush(enabled ? QColor(20, 26, 33) : text());
    p.drawEllipse(QPointF(enabled ? track.right() - 6.0 : track.left() + 6.0,
                          track.center().y()), 4.0, 4.0);

    const QRectF area(track.right() + 8.0, r.top(), r.right() - track.right() - 12.0, r.height());
    if (area.width() >= 16.0)
        label(p, area, enabled ? QStringLiteral("직접 조작 켬") : QStringLiteral("직접 조작 끔"),
              enabled ? text() : muted());
}

} // namespace detail

// Same rectangle whether enabled or not, so the control never moves on click.
inline QRectF toggleRect(QSize size) {
    const qreal width = qMax(0, size.width());
    const qreal height = qMax(0, size.height());
    const qreal x = width >= 160.0 ? detail::kMargin : 4.0;
    const qreal w = qBound(qreal(0.0), width - 2.0 * x, qreal(126.0));
    const qreal h = qMin(qreal(28.0), height);
    const qreal y = qBound(qreal(0.0), height - h - 4.0, qreal(48.0));
    return QRectF(x, y, w, h);
}

inline int pick(const Hud &hud, QPointF point) {
    if (!hud.enabled || hud.actor.isEmpty())
        return -1;
    int best = -1;
    qreal bestDistance = detail::kPickRadius;
    for (const Marker &m : hud.markers) {
        if (!detail::usable(m))
            continue;
        const qreal distance = QLineF(m.point, point).length();
        // On an exact tie, prefer the endpoint (lower id).
        if (distance < bestDistance || (distance == bestDistance && (best < 0 || m.id < best))) {
            best = m.id;
            bestDistance = distance;
        }
    }
    return best;
}

inline void paint(QPainter &p, QSize size, const Hud &hud) {
    if (size.isEmpty())
        return;
    p.save();
    p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
    const QRectF toggleArea = toggleRect(size);

    if (hud.enabled) {
        // Handles go above the information box so they stay visible and grabbable.
        detail::info(p, size, toggleArea, hud);
        if (!hud.actor.isEmpty()) {
            if (hud.dragging>=0 && !hud.contact.isEmpty()) {
                const QPointF c=hud.contactPoint;
                p.save();
                p.setPen(QPen(QColor(9,14,20,200),4,Qt::SolidLine,Qt::RoundCap));
                p.drawLine(c-QPointF(10,0),c+QPointF(10,0));
                p.setPen(QPen(detail::leftSide(),2,Qt::SolidLine,Qt::RoundCap));
                p.drawLine(c-QPointF(10,0),c+QPointF(10,0));
                p.setBrush(detail::leftSide());
                p.drawEllipse(c,2,2);
                p.restore();
            }
            const int activeId = hud.dragging >= 0 ? hud.dragging : hud.hovered;
            const Marker *active = nullptr;
            for (const Marker &m : hud.markers) {
                if (!detail::usable(m))
                    continue;
                if (m.id == activeId)
                    active = &m;
                else
                    detail::marker(p, m, hud);
            }
            if (active) {
                if (hud.dragging>=0) detail::axes(p,hud,active->point);
                detail::marker(p, *active, hud);
                // While dragging, keep the model clear unless the limit is reached.
                if (hud.dragging < 0)
                    detail::tag(p, size, active->point, detail::isHip(active->id) && hud.figure ? QStringLiteral("인물 전체") : detail::name(active->id), detail::text());
                else if (hud.limited)
                    detail::tag(p, size, active->point, QStringLiteral("한계"), detail::limit());
            }
        }
    }

    detail::toggle(p, toggleArea, hud.enabled);
    p.restore();
}

} // namespace direct
