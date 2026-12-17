#include "DraftMonitor.h"

#include <QMetaObject>
#include <QQuickWindow>
#include <QSGSimpleTextureNode>
#include <QSGTexture>

#include <qassimz/draft.h>

DraftMonitor::DraftMonitor(QQuickItem *parent) : QQuickItem(parent)
{
    setFlag(ItemHasContents, true);
    // Asks for a new paint about once per screen refresh; a paint with no new frame copies nothing.
    m_tick.setInterval(15);
    connect(&m_tick, &QTimer::timeout, this, [this] { if (isVisible()) update(); });
}

void DraftMonitor::setPlayback(qd_playback *playback)
{
    m_playback = playback;
    m_uploaded = -2;
    if (playback) m_tick.start();
    else m_tick.stop();
    update();
}

QSGNode *DraftMonitor::updatePaintNode(QSGNode *old, UpdatePaintNodeData *)
{
    auto *node = static_cast<QSGSimpleTextureNode *>(old);
    if (!m_playback || !window()) {
        delete node;
        if (m_shown != -1) {
            m_shown = -1;
            QMetaObject::invokeMethod(this, &DraftMonitor::shownFrameChanged, Qt::QueuedConnection);
        }
        return nullptr;
    }
    int w = 0, h = 0;
    const long long index = qd_playback_frame(m_playback, nullptr, 0, &w, &h);
    if (index < 0 || w <= 0 || h <= 0) return node;   // nothing rendered yet: keep what is shown
    if (!node) node = new QSGSimpleTextureNode;
    if (index != m_uploaded || !node->texture()) {
        if (m_frame.width() != w || m_frame.height() != h) m_frame = QImage(w, h, QImage::Format_RGBA8888);
        int fw = w, fh = h;
        const long long got = qd_playback_frame(m_playback, m_frame.bits(), int(m_frame.bytesPerLine()), &fw, &fh);
        if (got >= 0 && fw == w && fh == h) {
            node->setTexture(window()->createTextureFromImage(m_frame));
            node->setOwnsTexture(true);
            m_uploaded = got;
            if (m_shown != got) {
                m_shown = got;
                QMetaObject::invokeMethod(this, &DraftMonitor::shownFrameChanged, Qt::QueuedConnection);
            }
        }
    }
    // Fit inside the item, aspect kept, centred (the viewer's "Fit").
    const QRectF box = boundingRect();
    const double scale = std::min(box.width() / w, box.height() / h);
    const QSizeF size(w * scale, h * scale);
    node->setRect(QRectF(box.center() - QPointF(size.width() / 2, size.height() / 2), size));
    node->setFiltering(QSGTexture::Linear);
    return node;
}
