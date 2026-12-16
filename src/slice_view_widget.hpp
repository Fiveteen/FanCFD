#pragma once

#include "lbm_solver.hpp"
#include "stl_voxelizer.hpp"

#include <QImage>
#include <QWidget>

class SliceViewWidget : public QWidget {
    Q_OBJECT
public:
    explicit SliceViewWidget(QWidget* parent = nullptr);

    void setVoxelGrid(const VoxelGrid& grid);
    void setZSlice(int z_idx);
    void setFlowSlice(const LbmFlowSlice& slice);
    void clearFlowSlice();

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    void rebuildXyImage();
    void rebuildXzGeometryImage();

    VoxelGrid m_grid;
    int m_z_idx = 0;
    QImage m_xy_img;
    QImage m_xz_geom_img;
    QImage m_xz_flow_img;
    bool m_has_flow = false;
    double m_u_max_norm = 1.0;
};
