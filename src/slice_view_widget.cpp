#include "slice_view_widget.hpp"

#include <QPainter>
#include <algorithm>
#include <cmath>

namespace {

// Turbo-like perceptual colormap for normalized velocity |u|/U_in in [0, umax]
QRgb colormapVelocity(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    // 5-stop gradient: deep navy -> cyan -> green -> yellow -> red
    struct Stop { float pos; int r, g, b; };
    constexpr Stop stops[5] = {
        {0.00f,  20,  34,  92},
        {0.25f,  24, 155, 210},
        {0.50f,  52, 205, 118},
        {0.75f, 245, 200,  45},
        {1.00f, 232,  46,  38}
    };
    for (int i = 0; i < 4; ++i) {
        if (t <= stops[i + 1].pos) {
            float u = (t - stops[i].pos) / (stops[i + 1].pos - stops[i].pos);
            int r = static_cast<int>(stops[i].r + u * (stops[i + 1].r - stops[i].r));
            int g = static_cast<int>(stops[i].g + u * (stops[i + 1].g - stops[i].g));
            int b = static_cast<int>(stops[i].b + u * (stops[i + 1].b - stops[i].b));
            return qRgb(r, g, b);
        }
    }
    return qRgb(232, 46, 38);
}

} // namespace

SliceViewWidget::SliceViewWidget(QWidget* parent) : QWidget(parent) {
    setMinimumHeight(280);
}

void SliceViewWidget::setVoxelGrid(const VoxelGrid& grid) {
    m_grid = grid;
    m_z_idx = std::clamp(m_grid.nz / 2, 0, std::max(0, m_grid.nz - 1));
    m_has_flow = false;
    m_xz_flow_img = QImage();
    rebuildXyImage();
    rebuildXzGeometryImage();
    update();
}

void SliceViewWidget::setZSlice(int z_idx) {
    if (m_grid.nz <= 0) return;
    m_z_idx = std::clamp(z_idx, 0, m_grid.nz - 1);
    rebuildXyImage();
    update();
}

void SliceViewWidget::setFlowSlice(const LbmFlowSlice& slice) {
    if (slice.nx <= 0 || slice.nz <= 0 ||
        static_cast<int>(slice.speed_norm.size()) != slice.nx * slice.nz) {
        return;
    }
    m_u_max_norm = std::max(1.5, slice.u_max_norm);
    // Display Z horizontally (left=inlet -> right=outlet), X vertically
    QImage img(slice.nz, slice.nx, QImage::Format_RGB32);
    const float inv_max = 1.0f / static_cast<float>(std::min(m_u_max_norm, 6.0));
    for (int x = 0; x < slice.nx; ++x) {
        QRgb* row = reinterpret_cast<QRgb*>(img.scanLine(x));
        for (int z = 0; z < slice.nz; ++z) {
            float v = slice.speed_norm[x * slice.nz + z];
            if (v < 0.0f) {
                row[z] = qRgb(38, 42, 50); // Solid wall
            } else {
                row[z] = colormapVelocity(v * inv_max);
            }
        }
    }
    m_xz_flow_img = std::move(img);
    m_has_flow = true;
    update();
}

void SliceViewWidget::clearFlowSlice() {
    m_has_flow = false;
    m_xz_flow_img = QImage();
    update();
}

void SliceViewWidget::rebuildXyImage() {
    if (m_grid.nx <= 0 || m_grid.ny <= 0 || m_grid.nz <= 0) {
        m_xy_img = QImage();
        return;
    }
    QImage img(m_grid.nx, m_grid.ny, QImage::Format_RGB32);
    for (int y = 0; y < m_grid.ny; ++y) {
        QRgb* row = reinterpret_cast<QRgb*>(img.scanLine(m_grid.ny - 1 - y));
        for (int x = 0; x < m_grid.nx; ++x) {
            row[x] = m_grid.at(x, y, m_z_idx) ? qRgb(56, 189, 248) : qRgb(24, 28, 36);
        }
    }
    m_xy_img = std::move(img);
}

void SliceViewWidget::rebuildXzGeometryImage() {
    if (m_grid.nx <= 0 || m_grid.ny <= 0 || m_grid.nz <= 0) {
        m_xz_geom_img = QImage();
        return;
    }
    int y_mid = m_grid.ny / 2;
    QImage img(m_grid.nz, m_grid.nx, QImage::Format_RGB32);
    for (int x = 0; x < m_grid.nx; ++x) {
        QRgb* row = reinterpret_cast<QRgb*>(img.scanLine(x));
        for (int z = 0; z < m_grid.nz; ++z) {
            row[z] = m_grid.at(x, y_mid, z) ? qRgb(249, 115, 22) : qRgb(24, 28, 36);
        }
    }
    m_xz_geom_img = std::move(img);
}

void SliceViewWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const bool dark = palette().window().color().lightness() < 128;
    const QColor bg = dark ? QColor(24, 26, 32) : QColor(245, 247, 250);
    const QColor text_col = dark ? QColor(225, 230, 238) : QColor(32, 36, 44);
    const QColor border_col = dark ? QColor(62, 68, 82) : QColor(200, 206, 216);

    p.fillRect(rect(), bg);

    if (m_xy_img.isNull()) {
        p.setPen(text_col);
        p.drawText(rect(), Qt::AlignCenter, "Загрузите STL-файл решётки для просмотра срезов геометрии и поля скоростей CFD");
        return;
    }

    const int pad = 14;
    const int header_h = 26;
    const int half_w = (width() - 3 * pad) / 2;
    const int avail_h = std::max(80, height() - 2 * pad - header_h);

    QRect left_box(pad, pad + header_h, half_w, avail_h);
    QRect right_box(2 * pad + half_w, pad + header_h, half_w, avail_h);

    QFont bf = font();
    bf.setBold(true);
    p.setFont(bf);
    p.setPen(text_col);
    p.drawText(QRect(pad, pad, half_w, header_h), Qt::AlignLeft | Qt::AlignVCenter,
               QString("Срез XY (Z = %1 / %2 мм)")
                   .arg((m_z_idx + 0.5) * m_grid.dx_mm, 0, 'f', 2)
                   .arg(m_grid.nz * m_grid.dx_mm, 0, 'f', 2));

    QString right_title = m_has_flow
        ? QString("Поле скоростей CFD XZ |u|/U_вх (вход -> выход, макс ~%1x)")
              .arg(std::min(m_u_max_norm, 6.0), 0, 'f', 1)
        : QString("Профиль XZ (центр по Y, ось Z горизонтально)");
    p.drawText(QRect(2 * pad + half_w, pad, half_w, header_h),
               Qt::AlignLeft | Qt::AlignVCenter, right_title);

    auto drawScaled = [&](const QImage& img, const QRect& box) {
        if (img.isNull()) return;
        QSize scaled = img.size().scaled(box.size(), Qt::KeepAspectRatio);
        QRect dst(box.x() + (box.width() - scaled.width()) / 2,
                  box.y() + (box.height() - scaled.height()) / 2,
                  scaled.width(), scaled.height());
        p.drawImage(dst, img);
        p.setPen(QPen(border_col, 1.0));
        p.drawRect(dst);
    };

    drawScaled(m_xy_img, left_box);
    drawScaled(m_has_flow ? m_xz_flow_img : m_xz_geom_img, right_box);
}
