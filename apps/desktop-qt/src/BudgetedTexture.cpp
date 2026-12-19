#include "BudgetedTexture.h"
#include "PaperAppearance.h"
#include <QQuickWindow>
#include <QSGImageNode>
#include <QSGClipNode>
#include <QQuickItem>
#include <cmath>

namespace {
// Fractional translations keep native sampling. Actual scaling (including
// LOD/history and thumbnails) still requires linear filtering.
bool nativeSpan(qreal target, qreal source) {
    return source > 0 && std::isfinite(source) && std::isfinite(target)
        && qAbs(target - source) <= 1e-5 * source;
}

// The software renderer needs one image node per rect, but both borrow exactly one texture.
// Destroy every borrowing node before its texture, and keep the existing one payload lease.
// An explicit transform root preserves the parent's offset for both software image siblings.
class SoftwarePaperNode final : public QSGTransformNode {
public:
    SoftwarePaperNode(QQuickWindow *window, QSGImageNode *first, QSGTexture *texture)
        : m_window(window), m_texture(texture) {
        setFlag(UsePreprocess);
        addPiece(0, first);
    }

    ~SoftwarePaperNode() override {
        while (auto *child = firstChild()) { removeChildNode(child); delete child; }
        delete m_texture;
    }

    bool setRects(const PaperAppearance::Quad *quads, int count, const QSize &pixels) {
        std::array<QRectF, 2> images;
        for (int i = 0; i < count; ++i) {
            const auto &s = quads[i].source;
            const auto &t = quads[i].target;
            if (s.isEmpty() || t.isEmpty()) return false;
            // The raster engine rounds fractional source rectangles. Keep the full
            // image transform across an interleaf cut and clip in destination space.
            const qreal w = t.width() / s.width();
            const qreal h = t.height() / s.height();
            images[i] = QRectF(t.x() - s.x()*w, t.y() - s.y()*h, w, h);
            if (!images[i].isValid() || !std::isfinite(images[i].left()) || !std::isfinite(images[i].top())
                || !std::isfinite(images[i].right()) || !std::isfinite(images[i].bottom())) return false;
        }
        if (count == 2 && m_count == 1) {
            auto *second = m_window->createImageNode();
            if (!second) return false;
            addPiece(1, second);
        } else if (count == 1 && m_count == 2) {
            removeChildNode(m_pieces[1].clip);
            delete m_pieces[1].clip;
            m_pieces[1] = {};
        }
        m_count = count;
        m_pixels = pixels;
        for (int i = 0; i < count; ++i) {
            const auto &t = quads[i].target;
            auto &piece = m_pieces[i];
            piece.image->setRect(images[i]);
            piece.image->setSourceRect(QRectF(QPointF(), pixels));
            if (piece.clip->clipRect() != t) {
                piece.clip->setClipRect(t);
                QSGGeometry::updateRectGeometry(piece.clip->geometry(), t);
                piece.clip->markDirty(DirtyGeometry);
            }
        }
        return true;
    }

    void preprocess() override {
        // Ancestors can animate after the last item sync. Inspect the live graph,
        // not QQuickItem properties, when choosing the software sampling filter.
        QMatrix4x4 world;
        for (auto *node = parent(); node; node = node->parent())
            if (node->type() == TransformNodeType)
                world = static_cast<QSGTransformNode *>(node)->matrix() * world;
        const auto scene = world.toTransform();
        const auto dpr = m_window->effectiveDevicePixelRatio();
        for (int i = 0; i < m_count; ++i) {
            auto *image = m_pieces[i].image;
            const auto r = image->rect();
            const bool native = scene.type() <= QTransform::TxScale
                && nativeSpan(r.width() * scene.m11() * dpr, m_pixels.width())
                && nativeSpan(r.height() * scene.m22() * dpr, m_pixels.height());
            const auto filter = native ? QSGTexture::Nearest : QSGTexture::Linear;
            if (image->filtering() != filter) image->setFiltering(filter);
        }
    }

private:
    void addPiece(int i, QSGImageNode *image) {
        auto *clip = new QSGClipNode;
        clip->setGeometry(new QSGGeometry(QSGGeometry::defaultAttributes_Point2D(), 4));
        clip->geometry()->setDrawingMode(QSGGeometry::DrawTriangleStrip);
        clip->setFlag(OwnsGeometry);
        clip->setIsRectangular(true);
        image->setTexture(m_texture);
        image->setOwnsTexture(false);
        clip->appendChildNode(image);
        appendChildNode(clip);
        m_pieces[i] = {clip, image};
    }
    struct Piece { QSGClipNode *clip; QSGImageNode *image; };
    std::array<Piece, 2> m_pieces{};
    QQuickWindow *m_window;
    QSGTexture *m_texture;
    QSize m_pixels;
    int m_count = 1;
};
}

void BudgetedTexture::clear(){if(m_child){removeChildNode(m_child);delete m_child;m_child=nullptr;}m_texture.reset();m_source={};m_quadCount=0;m_traceSource.clear();m_traceCurrent=false;}
BudgetedTexture::~BudgetedTexture(){QObject::disconnect(m_stopConnection);clear();}
bool BudgetedTexture::setImage(QQuickWindow *window,const ResidentImage &image,int appearance) {
    m_traceCurrent=false;
    if(image.isNull())return false;
    if(!m_stopConnection)m_stopConnection=QObject::connect(window,&QQuickWindow::sceneGraphAboutToStop,m_owner,[this] {
        clear();QMetaObject::invokeMethod(m_owner,[owner=m_owner]{owner->update();},Qt::QueuedConnection);
    },Qt::DirectConnection);
    const bool software=window->rendererInterface()->graphicsApi()==QSGRendererInterface::Software;
    if(m_child && m_source.pixels.cacheKey()==image.pixels.cacheKey() && (!software || m_appearance==appearance)) {
        m_appearance=appearance;m_traceCurrent=true;return true;
    }
    auto lease=RenderBudget::reserve(RenderBudget::Kind::Texture,qint64(image.pixels.width())*image.pixels.height()*4);
    if(!lease)return false;
    QSGNode *replacement=nullptr;
    if(software) {
        auto *node=window->createImageNode();
        if(node) {
            auto *texture=window->createTextureFromImage(PaperAppearance::displayImage(image.pixels,appearance));
            if(texture)replacement=new SoftwarePaperNode(window,node,texture);
            else delete node;
        }
    }else replacement=PaperAppearance::createNode(window,image.pixels,appearance);
    if(!replacement)return false;
    if(m_child){removeChildNode(m_child);delete m_child;}
    m_texture=std::move(lease);m_source=image;m_child=replacement;m_appearance=appearance;m_software=software;m_quadCount=0;m_traceSource.clear();
    appendChildNode(m_child);m_traceCurrent=true;return true;
}
void BudgetedTexture::setRect(const QRectF &target,const QRectF &source) {
    const PaperAppearance::Quad quad{target,source};setRects(&quad,1);
}
bool BudgetedTexture::setRects(const PaperAppearance::Quad *quads,int count) {
    if(!m_child || !quads || (count!=1 && count!=2)){m_traceCurrent=false;return false;}
    if (m_software) {
        if (!static_cast<SoftwarePaperNode *>(m_child)->setRects(quads,count,m_source.pixels.size())) {
            m_traceCurrent=false;
            return false;
        }
    } else {
        bool native = true;
        const auto origin=m_owner->mapToScene(QPointF(0,0));
        const auto x=m_owner->mapToScene(QPointF(1,0))-origin;
        const auto y=m_owner->mapToScene(QPointF(0,1))-origin;
        const double dpr=m_owner->window()?m_owner->window()->effectiveDevicePixelRatio():1;
        for(int i=0;i<count;++i) {
            const auto &q=quads[i];
            const double sx=q.source.width()*m_source.pixels.width(),sy=q.source.height()*m_source.pixels.height();
            const double tx=q.target.width()*x.x()*dpr,ty=q.target.height()*y.y()*dpr;
            if (qAbs(x.y()) > 1e-7 || qAbs(y.x()) > 1e-7 ||
                !nativeSpan(tx, sx) || !nativeSpan(ty, sy)) native = false;
        }
        PaperAppearance::updateNodeQuads(m_child,quads,count,m_appearance,native);
    }
    for(int i=0;i<count;++i)m_quads[i]=quads[i];m_quadCount=count;return true;
}
