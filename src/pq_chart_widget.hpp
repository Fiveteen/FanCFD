#pragma once

#include "fan_curve.hpp"

#include <QWidget>
#include <vector>

class PqChartWidget : public QWidget {
    Q_OBJECT
public:
    explicit PqChartWidget(QWidget* parent = nullptr);

    void setData(const FanSpec& fan,
                 const OperatingPoint& op,
                 const std::vector<CfdPoint>& cfd_pts);
    bool savePng(const QString& path);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    FanSpec m_fan;
    OperatingPoint m_op;
    std::vector<CfdPoint> m_pts;
};
