#include "pq_chart_widget.hpp"

#include <QPaintEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <algorithm>
#include <cmath>

PqChartWidget::PqChartWidget(QWidget* parent) : QWidget(parent) {
    setMinimumHeight(320);
}

void PqChartWidget::setData(const FanSpec& fan,
                            const OperatingPoint& op,
                            const std::vector<CfdPoint>& cfd_pts) {
    m_fan = fan;
    m_op = op;
    m_pts = cfd_pts;
    update();
}

bool PqChartWidget::savePng(const QString& path) {
    QPixmap pix(size() * devicePixelRatioF());
    pix.setDevicePixelRatio(devicePixelRatioF());
    render(&pix);
    return pix.save(path, "PNG");
}

void PqChartWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QRectF full = rect();
    const bool dark = palette().window().color().lightness() < 128;
    const QColor bg = dark ? QColor(24, 26, 32) : QColor(250, 251, 253);
    const QColor grid_col = dark ? QColor(52, 56, 68) : QColor(222, 226, 232);
    const QColor text_col = dark ? QColor(225, 230, 238) : QColor(32, 36, 44);
    const QColor sub_col = dark ? QColor(155, 162, 176) : QColor(100, 108, 120);

    p.fillRect(full, bg);

    const double margin_l = 66.0;
    const double margin_r = 28.0;
    const double margin_t = 48.0;
    const double margin_b = 54.0;
    QRectF plot(margin_l, margin_t,
                std::max(100.0, full.width() - margin_l - margin_r),
                std::max(100.0, full.height() - margin_t - margin_b));

    const double q_max = std::max(1.0, m_fan.max_cfm * 1.05);
    const double p_max_mm = std::max(0.5, m_fan.max_mmh2o * 1.25);

    auto mapX = [&](double q_cfm) {
        return plot.left() + (q_cfm / q_max) * plot.width();
    };
    auto mapY = [&](double p_mm) {
        return plot.bottom() - (p_mm / p_max_mm) * plot.height();
    };

    // Title
    p.setPen(text_col);
    QFont tf = font();
    tf.setBold(true);
    tf.setPointSizeF(tf.pointSizeF() + 2.0);
    p.setFont(tf);
    p.drawText(QRectF(margin_l, 8, plot.width(), 24), Qt::AlignLeft | Qt::AlignVCenter,
               QString::fromStdString(m_fan.name) + " — Напорная кривая P–Q и сопротивление сетки");

    // Grid lines
    p.setFont(font());
    const int nx_ticks = 6;
    const int ny_ticks = 5;
    for (int i = 0; i <= nx_ticks; ++i) {
        double qv = (q_max * i) / nx_ticks;
        double x = mapX(qv);
        p.setPen(QPen(grid_col, 1.0));
        p.drawLine(QPointF(x, plot.top()), QPointF(x, plot.bottom()));
        p.setPen(sub_col);
        p.drawText(QRectF(x - 30, plot.bottom() + 6, 60, 20), Qt::AlignCenter,
                   QString::number(qv, 'f', 0));
    }
    for (int j = 0; j <= ny_ticks; ++j) {
        double pv = (p_max_mm * j) / ny_ticks;
        double y = mapY(pv);
        p.setPen(QPen(grid_col, 1.0));
        p.drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y));
        p.setPen(sub_col);
        p.drawText(QRectF(4, y - 10, margin_l - 12, 20), Qt::AlignRight | Qt::AlignVCenter,
                   QString::number(pv, 'f', 2));
    }

    // Axes labels
    p.setPen(text_col);
    p.drawText(QRectF(plot.left(), full.bottom() - 24, plot.width(), 20), Qt::AlignCenter,
               "Воздушный поток, CFM");
    p.save();
    p.translate(16, plot.center().y());
    p.rotate(-90);
    p.drawText(QRectF(-120, -10, 240, 20), Qt::AlignCenter, "Статическое давление, мм H2O");
    p.restore();

    // Border
    p.setPen(QPen(sub_col, 1.2));
    p.drawRect(plot);

    p.save();
    p.setClipRect(plot);

    const double A = m_fan.effectiveAreaM2();
    const double Qmax_m3s = m_fan.maxFlowM3s();
    const int N_SAMPLES = 200;

    // 1. Fan P-Q Curve
    QPainterPath fan_path;
    for (int i = 0; i <= N_SAMPLES; ++i) {
        double q_frac = static_cast<double>(i) / N_SAMPLES;
        double q_cfm = q_frac * m_fan.max_cfm;
        double p_mm = m_fan.evalPressurePa(q_frac) / 9.80665;
        QPointF pt(mapX(q_cfm), mapY(p_mm));
        if (i == 0) fan_path.moveTo(pt);
        else fan_path.lineTo(pt);
    }
    p.setPen(QPen(QColor(59, 130, 246), 2.8));
    p.drawPath(fan_path);

    // 2. Reference standard grille (K=1.0)
    if (A > 0 && Qmax_m3s > 0) {
        QPainterPath ref_path;
        for (int i = 0; i <= N_SAMPLES; ++i) {
            double q_cfm = (q_max * i) / N_SAMPLES;
            double q_m3s = q_cfm * 0.0283168466 / 60.0;
            double U = q_m3s / A;
            double p_mm = (0.5 * 1.184 * 1.0 * U * U) / 9.80665;
            QPointF pt(mapX(q_cfm), mapY(p_mm));
            if (i == 0) ref_path.moveTo(pt);
            else ref_path.lineTo(pt);
        }
        QPen ref_pen(QColor(16, 185, 129), 2.0, Qt::DashLine);
        p.setPen(ref_pen);
        p.drawPath(ref_path);
    }

    // 3. Grille CFD Curve
    if (m_op.valid && A > 0) {
        QPainterPath grille_path;
        for (int i = 0; i <= N_SAMPLES; ++i) {
            double q_cfm = (q_max * i) / N_SAMPLES;
            double q_m3s = q_cfm * 0.0283168466 / 60.0;
            double U = q_m3s / A;
            double dp_pa = m_op.darcy_a * U + m_op.forchheimer_b * U * U;
            double p_mm = dp_pa / 9.80665;
            QPointF pt(mapX(q_cfm), mapY(p_mm));
            if (i == 0) grille_path.moveTo(pt);
            else grille_path.lineTo(pt);
        }
        p.setPen(QPen(QColor(239, 68, 68), 2.8));
        p.drawPath(grille_path);

        // Simulated CFD data points mapped to CFM
        p.setBrush(QColor(245, 158, 11));
        p.setPen(QPen(Qt::white, 1.2));
        for (const auto& pt_cfd : m_pts) {
            double q_m3s = pt_cfd.U_phys * A;
            double q_cfm = q_m3s * 60.0 / 0.0283168466;
            double p_mm = pt_cfd.dp_pa / 9.80665;
            if (q_cfm <= q_max && p_mm <= p_max_mm * 1.2) {
                p.drawEllipse(QPointF(mapX(q_cfm), mapY(p_mm)), 4.5, 4.5);
            }
        }

        // Operating point crosshair + marker
        QPointF op_pt(mapX(m_op.q_cfm), mapY(m_op.dp_mmh2o));
        QPen guide_pen(QColor(239, 68, 68, 130), 1.2, Qt::DotLine);
        p.setPen(guide_pen);
        p.drawLine(QPointF(op_pt.x(), plot.bottom()), op_pt);
        p.drawLine(QPointF(plot.left(), op_pt.y()), op_pt);

        p.setBrush(QColor(239, 68, 68));
        p.setPen(QPen(Qt::white, 2.0));
        p.drawEllipse(op_pt, 6.5, 6.5);
    }

    p.restore();

    // Legend box in top-right of plot
    const double leg_w = 305.0;
    const double leg_h = m_op.valid ? 106.0 : 62.0;
    QRectF leg(plot.right() - leg_w - 10, plot.top() + 10, leg_w, leg_h);
    p.setBrush(dark ? QColor(30, 33, 42, 225) : QColor(255, 255, 255, 230));
    p.setPen(QPen(grid_col, 1.0));
    p.drawRoundedRect(leg, 6, 6);

    auto drawLegItem = [&](int row, QColor col, Qt::PenStyle st, const QString& label) {
        double y = leg.top() + 18 + row * 22;
        p.setPen(QPen(col, 2.5, st));
        p.drawLine(QPointF(leg.left() + 12, y), QPointF(leg.left() + 34, y));
        p.setPen(text_col);
        p.drawText(QRectF(leg.left() + 42, y - 10, leg.width() - 50, 20),
                   Qt::AlignLeft | Qt::AlignVCenter, label);
    };
    drawLegItem(0, QColor(59, 130, 246), Qt::SolidLine, "Кривая вентилятора P–Q");
    drawLegItem(1, QColor(16, 185, 129), Qt::DashLine, "Эталон: сотовая/проволочная сетка (K=1.0)");
    if (m_op.valid) {
        drawLegItem(2, QColor(239, 68, 68), Qt::SolidLine, "Испытуемая STL-сетка (GPU CFD)");
        p.setPen(text_col);
        QFont bf = font();
        bf.setBold(true);
        p.setFont(bf);
        p.drawText(QRectF(leg.left() + 12, leg.top() + 76, leg.width() - 24, 22),
                   Qt::AlignLeft | Qt::AlignVCenter,
                   QString("Точка: %1 CFM (-%2%) @ %3 мм H2O")
                       .arg(m_op.q_cfm, 0, 'f', 1)
                       .arg(m_op.flow_loss_pct, 0, 'f', 1)
                       .arg(m_op.dp_mmh2o, 0, 'f', 2));
        p.setFont(font());
    }
}
