#pragma once

#include "fan_curve.hpp"
#include "lbm_solver.hpp"
#include "pq_chart_widget.hpp"
#include "slice_view_widget.hpp"
#include "stl_voxelizer.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFutureWatcher>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QTableWidget>
#include <atomic>
#include <vector>

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(const QString& initial_stl = QString(), QWidget* parent = nullptr);
    ~MainWindow() override;

    bool loadStlFile(const QString& path);
    void runVoxelizePreview();

private slots:
    void onBrowseStl();
    void onPresetChanged(int idx);
    void onFanParamChanged();
    void onDomainModeChanged(int idx);
    void onStartSimulation();
    void onStopSimulation();
    void onSavePng();
    void onExportMarkdown();

signals:
    void sigStepUpdate(int point_idx, int total_points, const LbmStepUpdate& upd);
    void sigLogLine(const QString& line);
    void sigPointFinished(int point_idx, const LbmRunResult& res);
    void sigSweepFinished(bool cancelled, const QString& err);

private:
    void setupUi();
    void populateDevices();
    FanSpec currentFanSpec() const;
    VoxelConfig currentVoxelConfig() const;
    void recomputeOperatingPoint();
    void updateGeometryLabels();

    // Data state
    StlMesh m_mesh;
    bool m_mesh_loaded = false;
    VoxelGrid m_grid;
    bool m_grid_ready = false;
    std::vector<ComputeDevice> m_devices;
    std::vector<FanSpec> m_presets;
    std::vector<CfdPoint> m_cfd_points;
    OperatingPoint m_op;

    std::atomic<bool> m_cancel_flag{false};
    bool m_running = false;

    // UI Controls - STL & Domain
    QLineEdit* m_stl_path_edit = nullptr;
    QLabel* m_mesh_info_lbl = nullptr;
    QComboBox* m_device_combo = nullptr;
    QComboBox* m_domain_mode_combo = nullptr;
    QDoubleSpinBox* m_dx_spin = nullptr;
    QDoubleSpinBox* m_cell_w_spin = nullptr;
    QComboBox* m_dir_combo = nullptr;
    QLineEdit* m_vels_edit = nullptr;
    QSpinBox* m_steps_spin = nullptr;
    QDoubleSpinBox* m_ulat_spin = nullptr;
    QPushButton* m_voxelize_btn = nullptr;

    // UI Controls - Fan
    QComboBox* m_fan_preset_combo = nullptr;
    QDoubleSpinBox* m_cfm_spin = nullptr;
    QDoubleSpinBox* m_mmh2o_spin = nullptr;
    QDoubleSpinBox* m_rpm_spin = nullptr;
    QDoubleSpinBox* m_bore_spin = nullptr;
    QDoubleSpinBox* m_hub_spin = nullptr;
    QComboBox* m_curve_combo = nullptr;
    QComboBox* m_mount_combo = nullptr;

    // Run controls
    QPushButton* m_run_btn = nullptr;
    QPushButton* m_stop_btn = nullptr;
    QProgressBar* m_progress = nullptr;
    QLabel* m_status_lbl = nullptr;

    // Output widgets
    PqChartWidget* m_chart = nullptr;
    QLabel* m_kpi_lbl = nullptr;
    QTableWidget* m_points_table = nullptr;
    SliceViewWidget* m_slice_view = nullptr;
    QSlider* m_z_slider = nullptr;
    QLabel* m_z_slider_lbl = nullptr;
    QPlainTextEdit* m_log_edit = nullptr;
};
