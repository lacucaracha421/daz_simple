#pragma once
#include "dz3dviewport.h"
#include "dzcamera.h"
#include "dzline3.h"
#include <QMetaMethod>
#include <QQuaternion>
#include <QVector3D>
#include <cmath>

namespace direct {
inline QVector3D position(const DzVec3 &p) { return {p[0], p[1], p[2]}; }

// DAZ exposes the ray as an invokable even with SDK builds without Qt3D headers.
// Sample the actual viewport, including its aspect frame and orthographic views.
class Projection {
    struct Ray {
        QVector3D start, dir;
        bool at(QVector3D plane, QVector3D normal, QVector3D &point) const {
            float divisor = QVector3D::dotProduct(normal, dir);
            if (std::abs(divisor) < 1.e-6f) return false;
            float distance = QVector3D::dotProduct(plane - start, normal) / divisor;
            if (!std::isfinite(distance)) return false;
            point = start + dir * distance;
            return true;
        }
    };
    Ray center, horizontal, vertical;
    QVector3D forward, right, up;
    QPoint mid;
    int span = 1;
    bool basis(QVector3D origin, QVector3D &o, QVector3D &right, QVector3D &down) const {
        if (!center.at(origin, forward, o) || !horizontal.at(origin, forward, right)
            || !vertical.at(origin, forward, down)) return false;
        right -= o;
        down -= o;
        return right.lengthSquared() > 1.e-10f && down.lengthSquared() > 1.e-10f;
    }
public:
    bool read(Dz3DViewport *view) {
        if (!view || !view->getCamera()) return false;
        mid = QPoint(view->width()/2, view->height()/2);
        span = std::min(mid.x(), mid.y()) / 2;
        if (span < 2) return false;
        const auto q = view->getCamera()->getWSRot();
        const QQuaternion facing(q.getW(),-q.getX(),-q.getY(),-q.getZ());
        forward = facing.rotatedVector({0,0,-1});
        right = facing.rotatedVector({1,0,0});
        up = facing.rotatedVector({0,1,0});
        static const int index = Dz3DViewport::staticMetaObject.indexOfMethod("screenPositionToRay(DsPoint)");
        if (index < 0) return false;
        const QMetaMethod method = Dz3DViewport::staticMetaObject.method(index);
        auto ray = [&](Ray &out, const QPoint &p) {
            DzLine3 line;
            const DsPoint xy(p);
            if (!method.invoke(view, Qt::DirectConnection, Q_RETURN_ARG(DzLine3,line), Q_ARG(DsPoint,xy))) return false;
            out.start = position(line.getOrigin());
            out.dir = (position(line.getEnd()) - out.start).normalized();
            return !out.dir.isNull();
        };
        return ray(center,mid) && ray(horizontal,mid+QPoint(span,0)) && ray(vertical,mid+QPoint(0,span));
    }
    QQuaternion turn(QPointF offset, float twist) const {
        // Pitch and yaw follow the frozen camera. Roll is about the viewing ray.
        return QQuaternion::fromAxisAndAngle(forward,twist)
             * QQuaternion::fromAxisAndAngle(up,float(offset.x())*.45f)
             * QQuaternion::fromAxisAndAngle(right,float(offset.y())*.45f);
    }
    // Screen displacement on a plane through the camera's focal target.
    // This also accounts for the aspect frame and orthographic views.
    bool panBasis(QVector3D pivot,QVector3D &across,QVector3D &down) const {
        QVector3D origin;
        if (!basis(pivot,origin,across,down)) return false;
        across/=span;
        down/=span;
        return true;
    }
    bool project(QVector3D p, QPointF &pixel) const {
        if (QVector3D::dotProduct(p-center.start,center.dir) <= 0) return false;
        QVector3D o,x,y;
        if (!basis(p,o,x,y)) return false;
        auto c = QVector3D::crossProduct(x,y);
        const float d = c.lengthSquared();
        if (d < 1.e-15f) return false;
        pixel = mid + QPointF(QVector3D::dotProduct(QVector3D::crossProduct(p-o,y),c),
                              QVector3D::dotProduct(QVector3D::crossProduct(x,p-o),c)) * (span/d);
        return std::isfinite(pixel.x()) && std::isfinite(pixel.y());
    }
    bool pull(QVector3D start, QPointF delta, float depth, QVector3D &target) const {
        QPointF screen;
        if (!project(start,screen)) return false;
        depth = std::max(depth, 0.1f-QVector3D::dotProduct(start-center.start,forward));
        QVector3D o,x,y;
        if (!basis(start + forward*depth,o,x,y)) return false;
        const QPointF offset = (screen + delta - mid)/span;
        target = o + x*float(offset.x()) + y*float(offset.y());
        return true;
    }
    QPointF tangent(QVector3D root, QVector3D hinge, QVector3D tip, int side) const {
        const QVector3D axis = (tip-root).normalized();
        auto t = QVector3D::crossProduct(axis,hinge-root);
        QPointF a,b;
        if (t.length() > .5f && project(hinge,a) && project(hinge+t.normalized()*2.f,b)) {
            const qreal len = QLineF(a,b).length();
            if (len > .5) return (b-a)/len;
        }
        return QPointF(.7,side ? -.7 : .7);
    }
};
} // namespace direct
