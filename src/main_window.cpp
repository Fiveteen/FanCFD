#include "main_window.hpp"

#include <QApplication>
#include <QDateTime>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QMessageBox>
#include <QMetaObject>
#include <QScrollArea>
#include <QSplitter>
#include <QTabWidget>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrent>
#include <fstream>
#include <sstream>

Q_DECLARE_METATYPE(LbmStepUpdate)
Q_DECLARE_METATYPE(LbmRunResult)

MainWindow::MainWindow(const QString& initial_stl, QWidget* parent)
    : QMainWindow(parent) {
    qRegisterMetaType<LbmStepUpdate>("LbmStepUpdate");
    qRegisterMetaType<LbmRunResult>("LbmRunResult");

    m_presets = defaultFanPresets();
    setupUi();
    populateDevices();

    connect(this, &MainWindow::sigLogLine, this, [this](const QString& line) {
        m_log_edit->appendPlainText(line);
    });

    connect(this, &MainWindow::sigStepUpdate, this,
            [this](int point_idx, int total_points, const LbmStepUpdate& upd) {
        int pct_per_pt = 100 / std::max(1, total_points);
        int pt_pct = static_cast<int>((100.0 * upd.step) / std::max(1, upd.max_steps));
        m_progress->setValue(std::min(99, point_idx * pct_per_pt + (pt_pct * pct_per_pt) / 100));
        m_status_lbl->setText(
            QString("Point %1/%2 — step %3/%4 | dP = %5 Pa (%6 mmH2O) | u_out/u_in = %7")
                .arg(point_idx + 1)
                .arg(total_points)
                .arg(upd.step)
                .arg(upd.max_steps)
                .arg(upd.dp_pa, 0, 'f', 2)
                .arg(upd.dp_mmh2o, 0, 'f', 2)
                .arg(upd.u_ratio, 0, 'f', 3));
        m_slice_view->setFlowSlice(upd.xz_slice);
    });

    connect(this, &MainWindow::sigPointFinished, this,
            [this](int, const LbmRunResult& res) {
        if (!res.ok) return;
        CfdPoint pt;
        pt.U_phys = res.U_phys;
        pt.dp_pa = res.dp_pa;
        pt.K_loss = res.K_loss;
        m_cfd_points.push_back(pt);

        int row = m_points_table->rowCount();
        m_points_table->insertRow(row);
        m_points_table->setItem(row, 0, new QTableWidgetItem(QString::number(res.U_phys, 'f', 2)));
        m_points_table->setItem(row, 1, new QTableWidgetItem(res.flow_dir > 0 ? "+Z" : "-Z"));
        m_points_table->setItem(row, 2, new QTableWidgetItem(QString::number(res.dp_pa, 'f', 2)));
        m_points_table->setItem(row, 3, new QTableWidgetItem(QString::number(res.dp_mmh2o, 'f', 3)));
        m_points_table->setItem(row, 4, new QTableWidgetItem(QString::number(res.K_loss, 'f', 2)));
        m_points_table->setItem(row, 5, new QTableWidgetItem(QString::number(res.elapsed_sec, 'f', 1) + " s"));

        recomputeOperatingPoint();
    });

    connect(this, &MainWindow::sigSweepFinished, this,
            [this](bool cancelled, const QString& err) {
        m_running = false;
        m_run_btn->setEnabled(true);
        m_stop_btn->setEnabled(false);
        m_voxelize_btn->setEnabled(true);
        if (cancelled) {
            m_progress->setValue(0);
            m_status_lbl->setText("Simulation cancelled.");
            m_log_edit->appendPlainText("== Simulation cancelled by user ==");
        } else if (!err.isEmpty()) {
            m_status_lbl->setText("Error: " + err);
            m_log_edit->appendPlainText("ERROR: " + err);
            QMessageBox::warning(this, "CFD Solver Error", err);
        } else {
            m_progress->setValue(100);
            m_status_lbl->setText(
                QString("Completed: %1 CFM (-%2% flow loss) @ %3 mmH2O")
                    .arg(m_op.q_cfm, 0, 'f', 1)
                    .arg(m_op.flow_loss_pct, 0, 'f', 1)
                    .arg(m_op.dp_mmh2o, 0, 'f', 2));
            m_log_edit->appendPlainText("== CFD sweep completed ==");
        }
    });

    if (!initial_stl.isEmpty() && QFileInfo::exists(initial_stl)) {
        loadStlFile(initial_stl);
    }
    recomputeOperatingPoint();
}

MainWindow::~MainWindow() {
    m_cancel_flag.store(true);
}

void MainWindow::setupUi() {
    setWindowTitle("FanGrilleCFD — 3D GPU LBM Aerodynamic Grille Analyzer");
    resize(1360, 860);

    auto* central = new QWidget(this);
    setCentralWidget(central);
    auto* root_layout = new QHBoxLayout(central);
    root_layout->setContentsMargins(8, 8, 8, 8);

    auto* splitter = new QSplitter(Qt::Horizontal, central);
    root_layout->addWidget(splitter);

    // === LEFT PANEL (Scrollable controls) ===
    auto* left_scroll = new QScrollArea(splitter);
    left_scroll->setWidgetResizable(true);
    left_scroll->setMinimumWidth(370);
    left_scroll->setMaximumWidth(450);

    auto* left_widget = new QWidget(left_scroll);
    auto* left_lay = new QVBoxLayout(left_widget);
    left_lay->setSpacing(10);
    left_scroll->setWidget(left_widget);

    // 1. STL Group
    auto* stl_grp = new QGroupBox("1. STL Grille Geometry", left_widget);
    auto* stl_lay = new QVBoxLayout(stl_grp);
    auto* path_row = new QHBoxLayout();
    m_stl_path_edit = new QLineEdit(stl_grp);
    m_stl_path_edit->setPlaceholderText("Select fan grille .stl file...");
    auto* browse_btn = new QPushButton("Browse...", stl_grp);
    connect(browse_btn, &QPushButton::clicked, this, &MainWindow::onBrowseStl);
    path_row->addWidget(m_stl_path_edit, 1);
    path_row->addWidget(browse_btn);
    stl_lay->addLayout(path_row);
    m_mesh_info_lbl = new QLabel("No STL loaded.", stl_grp);
    m_mesh_info_lbl->setWordWrap(true);
    stl_lay->addWidget(m_mesh_info_lbl);
    left_lay->addWidget(stl_grp);

    // 2. CFD Domain & Solver Group
    auto* cfd_grp = new QGroupBox("2. CFD Domain & Solver (D3Q19 LBM LES)", left_widget);
    auto* cfd_form = new QFormLayout(cfd_grp);

    m_device_combo = new QComboBox(cfd_grp);
    cfd_form->addRow("Compute Device:", m_device_combo);

    m_domain_mode_combo = new QComboBox(cfd_grp);
    m_domain_mode_combo->addItem("Periodic Unit Cell (high-res lattice)");
    m_domain_mode_combo->addItem("Full Circular Fan Bore (non-periodic)");
    connect(m_domain_mode_combo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &MainWindow::onDomainModeChanged);
    cfd_form->addRow("Domain Mode:", m_domain_mode_combo);

    m_dx_spin = new QDoubleSpinBox(cfd_grp);
    m_dx_spin->setRange(0.08, 1.50);
    m_dx_spin->setSingleStep(0.025);
    m_dx_spin->setDecimals(3);
    m_dx_spin->setValue(0.150);
    m_dx_spin->setSuffix(" mm");
    cfd_form->addRow("Voxel Resolution (dx):", m_dx_spin);

    m_cell_w_spin = new QDoubleSpinBox(cfd_grp);
    m_cell_w_spin->setRange(5.0, 140.0);
    m_cell_w_spin->setSingleStep(1.0);
    m_cell_w_spin->setDecimals(1);
    m_cell_w_spin->setValue(22.0);
    m_cell_w_spin->setSuffix(" mm");
    cfd_form->addRow("Unit Cell Size (XY):", m_cell_w_spin);

    m_dir_combo = new QComboBox(cfd_grp);
    m_dir_combo->addItem("+Z (Forward)", +1);
    m_dir_combo->addItem("-Z (Reversed)", -1);
    cfd_form->addRow("Flow Direction:", m_dir_combo);

    m_vels_edit = new QLineEdit("0.40, 0.80, 1.50", cfd_grp);
    cfd_form->addRow("Sweep U (m/s):", m_vels_edit);

    m_steps_spin = new QSpinBox(cfd_grp);
    m_steps_spin->setRange(1500, 20000);
    m_steps_spin->setSingleStep(500);
    m_steps_spin->setValue(4500);
    cfd_form->addRow("Steps per Velocity:", m_steps_spin);

    m_ulat_spin = new QDoubleSpinBox(cfd_grp);
    m_ulat_spin->setRange(0.005, 0.050);
    m_ulat_spin->setSingleStep(0.002);
    m_ulat_spin->setDecimals(3);
    m_ulat_spin->setValue(0.012);
    cfd_form->addRow("Lattice u_lat (Ma):", m_ulat_spin);

    m_voxelize_btn = new QPushButton("Voxelize & Inspect Slices", cfd_grp);
    connect(m_voxelize_btn, &QPushButton::clicked, this, &MainWindow::runVoxelizePreview);
    cfd_form->addRow(m_voxelize_btn);
    left_lay->addWidget(cfd_grp);

    // 3. Fan Specs Group
    auto* fan_grp = new QGroupBox("3. Fan P-Q & Mount Configuration", left_widget);
    auto* fan_form = new QFormLayout(fan_grp);

    m_fan_preset_combo = new QComboBox(fan_grp);
    for (const auto& p : m_presets) {
        m_fan_preset_combo->addItem(QString::fromStdString(p.name));
    }
    m_fan_preset_combo->addItem("Custom Fan");
    connect(m_fan_preset_combo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &MainWindow::onPresetChanged);
    fan_form->addRow("Fan Preset:", m_fan_preset_combo);

    m_cfm_spin = new QDoubleSpinBox(fan_grp);
    m_cfm_spin->setRange(5.0, 500.0);
    m_cfm_spin->setDecimals(2);
    m_cfm_spin->setSuffix(" CFM");
    fan_form->addRow("Max Airflow:", m_cfm_spin);

    m_mmh2o_spin = new QDoubleSpinBox(fan_grp);
    m_mmh2o_spin->setRange(0.1, 30.0);
    m_mmh2o_spin->setDecimals(2);
    m_mmh2o_spin->setSuffix(" mmH2O");
    fan_form->addRow("Max Static Pressure:", m_mmh2o_spin);

    m_rpm_spin = new QDoubleSpinBox(fan_grp);
    m_rpm_spin->setRange(300, 15000);
    m_rpm_spin->setDecimals(0);
    m_rpm_spin->setSuffix(" RPM");
    fan_form->addRow("Speed:", m_rpm_spin);

    m_bore_spin = new QDoubleSpinBox(fan_grp);
    m_bore_spin->setRange(30.0, 250.0);
    m_bore_spin->setDecimals(1);
    m_bore_spin->setSuffix(" mm");
    fan_form->addRow("Fan Bore Diameter:", m_bore_spin);

    m_hub_spin = new QDoubleSpinBox(fan_grp);
    m_hub_spin->setRange(0.0, 120.0);
    m_hub_spin->setDecimals(1);
    m_hub_spin->setSuffix(" mm");
    fan_form->addRow("Fan Hub Diameter:", m_hub_spin);

    m_curve_combo = new QComboBox(fan_grp);
    m_curve_combo->addItem("Typical SP (tip-ring / 9-blade)");
    m_curve_combo->addItem("Linear (conservative)");
    m_curve_combo->addItem("Convex (high-efficiency)");
    fan_form->addRow("P-Q Curve Shape:", m_curve_combo);

    m_mount_combo = new QComboBox(fan_grp);
    m_mount_combo->addItem("Flush on fan (swept annulus)");
    m_mount_combo->addItem("5-10 mm spacer (full bore)");
    fan_form->addRow("Mount Mode:", m_mount_combo);

    // Apply initial preset values before connecting change signals
    onPresetChanged(0);
    for (auto* sb : {m_cfm_spin, m_mmh2o_spin, m_rpm_spin, m_bore_spin, m_hub_spin}) {
        connect(sb, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
                this, &MainWindow::onFanParamChanged);
    }
    connect(m_curve_combo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &MainWindow::onFanParamChanged);
    connect(m_mount_combo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &MainWindow::onFanParamChanged);

    left_lay->addWidget(fan_grp);

    // 4. Run Box
    auto* run_grp = new QGroupBox("4. Simulation Control", left_widget);
    auto* run_lay = new QVBoxLayout(run_grp);
    auto* btn_row = new QHBoxLayout();
    m_run_btn = new QPushButton("Run 3D CFD Sweep", run_grp);
    m_run_btn->setMinimumHeight(36);
    m_run_btn->setStyleSheet("font-weight: bold;");
    m_stop_btn = new QPushButton("Stop", run_grp);
    m_stop_btn->setMinimumHeight(36);
    m_stop_btn->setEnabled(false);
    connect(m_run_btn, &QPushButton::clicked, this, &MainWindow::onStartSimulation);
    connect(m_stop_btn, &QPushButton::clicked, this, &MainWindow::onStopSimulation);
    btn_row->addWidget(m_run_btn, 2);
    btn_row->addWidget(m_stop_btn, 1);
    run_lay->addLayout(btn_row);

    m_progress = new QProgressBar(run_grp);
    m_progress->setRange(0, 100);
    m_progress->setValue(0);
    run_lay->addWidget(m_progress);

    m_status_lbl = new QLabel("Ready.", run_grp);
    m_status_lbl->setWordWrap(true);
    run_lay->addWidget(m_status_lbl);
    left_lay->addWidget(run_grp);
    left_lay->addStretch(1);

    // === RIGHT PANEL (Tabs) ===
    auto* tabs = new QTabWidget(splitter);

    // Tab 1: P-Q Curve & Results
    auto* tab1 = new QWidget(tabs);
    auto* t1_lay = new QVBoxLayout(tab1);
    m_chart = new PqChartWidget(tab1);
    t1_lay->addWidget(m_chart, 3);

    m_kpi_lbl = new QLabel("Run a CFD sweep (or load an STL and click Run) to compute the fan operating point.", tab1);
    m_kpi_lbl->setWordWrap(true);
    m_kpi_lbl->setFrameStyle(QFrame::StyledPanel | QFrame::Plain);
    m_kpi_lbl->setMargin(10);
    t1_lay->addWidget(m_kpi_lbl);

    m_points_table = new QTableWidget(0, 6, tab1);
    m_points_table->setHorizontalHeaderLabels({"U (m/s)", "Dir", "dP (Pa)", "dP (mmH2O)", "Loss Coeff K", "Runtime"});
    m_points_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    m_points_table->setMaximumHeight(160);
    t1_lay->addWidget(m_points_table, 1);

    auto* exp_row = new QHBoxLayout();
    auto* save_png_btn = new QPushButton("Save Chart PNG...", tab1);
    auto* exp_md_btn = new QPushButton("Export Report (.md)...", tab1);
    connect(save_png_btn, &QPushButton::clicked, this, &MainWindow::onSavePng);
    connect(exp_md_btn, &QPushButton::clicked, this, &MainWindow::onExportMarkdown);
    exp_row->addStretch(1);
    exp_row->addWidget(save_png_btn);
    exp_row->addWidget(exp_md_btn);
    t1_lay->addLayout(exp_row);
    tabs->addTab(tab1, "P-Q Curve & Operating Point");

    // Tab 2: Slices & Live CFD Field
    auto* tab2 = new QWidget(tabs);
    auto* t2_lay = new QVBoxLayout(tab2);
    m_slice_view = new SliceViewWidget(tab2);
    t2_lay->addWidget(m_slice_view, 1);
    auto* z_row = new QHBoxLayout();
    m_z_slider_lbl = new QLabel("Z Layer: 0", tab2);
    m_z_slider = new QSlider(Qt::Horizontal, tab2);
    m_z_slider->setRange(0, 0);
    connect(m_z_slider, &QSlider::valueChanged, this, [this](int z) {
        m_slice_view->setZSlice(z);
        if (m_grid_ready) {
            m_z_slider_lbl->setText(QString("Z Layer: %1/%2 (%3 mm)")
                                        .arg(z + 1)
                                        .arg(m_grid.nz)
                                        .arg((z + 0.5) * m_grid.dx_mm, 0, 'f', 2));
        }
    });
    z_row->addWidget(m_z_slider_lbl);
    z_row->addWidget(m_z_slider, 1);
    t2_lay->addLayout(z_row);
    tabs->addTab(tab2, "Geometry Slices & 2D Flow Field");

    // Tab 3: Solver Log
    auto* tab3 = new QWidget(tabs);
    auto* t3_lay = new QVBoxLayout(tab3);
    m_log_edit = new QPlainTextEdit(tab3);
    m_log_edit->setReadOnly(true);
    QFont mono("Monospace");
    mono.setStyleHint(QFont::TypeWriter);
    m_log_edit->setFont(mono);
    t3_lay->addWidget(m_log_edit);
    tabs->addTab(tab3, "Solver Log");

    splitter->addWidget(left_scroll);
    splitter->addWidget(tabs);
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);
}

void MainWindow::populateDevices() {
    m_devices = enumerateComputeDevices();
    m_device_combo->clear();
    for (const auto& d : m_devices) {
        m_device_combo->addItem(QString::fromStdString(d.name + " — " + d.details));
    }
}

void MainWindow::onBrowseStl() {
    QString path = QFileDialog::getOpenFileName(
        this, "Open Fan Grille STL", QDir::homePath(), "STL Files (*.stl *.STL);;All Files (*)");
    if (!path.isEmpty()) {
        loadStlFile(path);
    }
}

bool MainWindow::loadStlFile(const QString& path) {
    std::string err;
    StlMesh loaded;
    if (!loaded.load(path.toStdString(), err)) {
        QMessageBox::critical(this, "STL Load Error", QString::fromStdString(err));
        return false;
    }
    m_mesh = std::move(loaded);
    m_mesh_loaded = true;
    m_stl_path_edit->setText(path);
    m_log_edit->appendPlainText(
        QString("Loaded STL: %1 (%2 triangles, %3 x %4 x %5 mm, volume %6 mm^3)")
            .arg(path)
            .arg(m_mesh.tris.size())
            .arg(m_mesh.sizeX(), 0, 'f', 2)
            .arg(m_mesh.sizeY(), 0, 'f', 2)
            .arg(m_mesh.sizeZ(), 0, 'f', 2)
            .arg(m_mesh.volume_mm3, 0, 'f', 1));
    runVoxelizePreview();
    return true;
}

VoxelConfig MainWindow::currentVoxelConfig() const {
    VoxelConfig vc;
    vc.mode = (m_domain_mode_combo->currentIndex() == 0) ? DomainMode::PeriodicUnitCell : DomainMode::FullBore;
    vc.dx_mm = m_dx_spin->value();
    vc.cell_width_mm = m_cell_w_spin->value();
    vc.cell_height_mm = m_cell_w_spin->value();
    vc.bore_diam_mm = m_bore_spin->value();
    vc.hub_diam_mm = (m_mount_combo->currentIndex() == 0) ? m_hub_spin->value() : 0.0;
    return vc;
}

void MainWindow::runVoxelizePreview() {
    if (!m_mesh_loaded) return;
    VoxelConfig vc = currentVoxelConfig();
    if (vc.mode == DomainMode::FullBore && vc.dx_mm < 0.35) {
        // Keep FullBore memory sane if user forgot to raise dx
        double est_n = (vc.bore_diam_mm / vc.dx_mm) * (vc.bore_diam_mm / vc.dx_mm) * (m_mesh.sizeZ() / vc.dx_mm + 80);
        if (est_n > 20e6) {
            m_dx_spin->setValue(0.50);
            vc.dx_mm = 0.50;
            m_log_edit->appendPlainText("Note: Adjusted dx to 0.50 mm for Full Bore domain to fit GPU VRAM.");
        }
    }
    m_grid = voxelizeStl(m_mesh, vc);
    m_grid_ready = true;
    m_slice_view->setVoxelGrid(m_grid);
    m_z_slider->setRange(0, std::max(0, m_grid.nz - 1));
    m_z_slider->setValue(m_grid.nz / 2);
    m_z_slider_lbl->setText(QString("Z Layer: %1/%2 (%3 mm)")
                                .arg(m_grid.nz / 2 + 1)
                                .arg(m_grid.nz)
                                .arg((m_grid.nz / 2 + 0.5) * m_grid.dx_mm, 0, 'f', 2));
    updateGeometryLabels();
}

void MainWindow::updateGeometryLabels() {
    if (!m_mesh_loaded || !m_grid_ready) return;
    m_mesh_info_lbl->setText(
        QString("<b>Triangles:</b> %1 | <b>Size:</b> %2 x %3 x %4 mm<br>"
                "<b>Grid:</b> %5 x %6 x %7 (dx=%8 mm)<br>"
                "<b>3D Porosity:</b> %9% | <b>Straight Z Open:</b> %10% | <b>Min Z-Slice:</b> %11%<br>"
                "<b>Hydraulic Diam D_h:</b> %12 mm")
            .arg(m_mesh.tris.size())
            .arg(m_mesh.sizeX(), 0, 'f', 1)
            .arg(m_mesh.sizeY(), 0, 'f', 1)
            .arg(m_mesh.sizeZ(), 0, 'f', 1)
            .arg(m_grid.nx).arg(m_grid.ny).arg(m_grid.nz)
            .arg(m_grid.dx_mm, 0, 'f', 3)
            .arg(m_grid.porosity * 100.0, 0, 'f', 1)
            .arg(m_grid.los_open_frac * 100.0, 0, 'f', 2)
            .arg(m_grid.min_z_open_frac * 100.0, 0, 'f', 1)
            .arg(m_grid.hydraulic_diam_mm, 0, 'f', 2));
}

void MainWindow::onDomainModeChanged(int idx) {
    bool is_unit = (idx == 0);
    m_cell_w_spin->setEnabled(is_unit);
    if (is_unit && m_dx_spin->value() > 0.30) {
        m_dx_spin->setValue(0.150);
    } else if (!is_unit && m_dx_spin->value() < 0.40) {
        m_dx_spin->setValue(0.500);
    }
    if (m_mesh_loaded) runVoxelizePreview();
}

void MainWindow::onPresetChanged(int idx) {
    if (idx < 0 || idx >= static_cast<int>(m_presets.size())) return;
    const auto& p = m_presets[idx];
    const bool blockers[] = {
        m_cfm_spin->blockSignals(true),
        m_mmh2o_spin->blockSignals(true),
        m_rpm_spin->blockSignals(true),
        m_bore_spin->blockSignals(true),
        m_hub_spin->blockSignals(true),
        m_curve_combo->blockSignals(true),
        m_mount_combo->blockSignals(true)
    };
    (void)blockers;
    m_cfm_spin->setValue(p.max_cfm);
    m_mmh2o_spin->setValue(p.max_mmh2o);
    m_rpm_spin->setValue(p.rpm);
    m_bore_spin->setValue(p.bore_diam_mm);
    m_hub_spin->setValue(p.hub_diam_mm);
    m_curve_combo->setCurrentIndex(static_cast<int>(p.curve_shape));
    m_mount_combo->setCurrentIndex(static_cast<int>(p.mount_mode));

    m_cfm_spin->blockSignals(false);
    m_mmh2o_spin->blockSignals(false);
    m_rpm_spin->blockSignals(false);
    m_bore_spin->blockSignals(false);
    m_hub_spin->blockSignals(false);
    m_curve_combo->blockSignals(false);
    m_mount_combo->blockSignals(false);

    recomputeOperatingPoint();
}

void MainWindow::onFanParamChanged() {
    recomputeOperatingPoint();
}

FanSpec MainWindow::currentFanSpec() const {
    FanSpec f;
    f.name = m_fan_preset_combo->currentText().toStdString();
    f.max_cfm = m_cfm_spin->value();
    f.max_mmh2o = m_mmh2o_spin->value();
    f.rpm = m_rpm_spin->value();
    f.bore_diam_mm = m_bore_spin->value();
    f.hub_diam_mm = m_hub_spin->value();
    f.curve_shape = static_cast<FanCurveShape>(m_curve_combo->currentIndex());
    f.mount_mode = static_cast<FanMountMode>(m_mount_combo->currentIndex());
    return f;
}

void MainWindow::recomputeOperatingPoint() {
    if (!m_chart) return;
    FanSpec fan = currentFanSpec();
    if (m_cfd_points.empty()) {
        m_op = OperatingPoint{};
        m_chart->setData(fan, m_op, m_cfd_points);
        return;
    }
    double a = 0.0, b = 0.0;
    fitDarcyForchheimer(m_cfd_points, a, b);
    m_op = solveOperatingPoint(fan, a, b);
    m_chart->setData(fan, m_op, m_cfd_points);

    if (m_op.valid) {
        m_kpi_lbl->setText(
            QString("<b>Operating Flow:</b> <span style='font-size:14px; color:#ef4444;'>%1 CFM (%2 m3/h)</span> "
                    "&nbsp;|&nbsp; <b>Expected Airflow Loss:</b> <span style='font-size:14px; color:#ef4444;'>-%3%</span> "
                    "(from %4 CFM)<br>"
                    "<b>Operating Pressure:</b> %5 mmH2O (%6 Pa) &nbsp;|&nbsp; "
                    "<b>Effective Area:</b> %7 cm2 &nbsp;|&nbsp; "
                    "<b>Darcy-Forchheimer:</b> dP(U) = %8*U + %9*U^2 Pa &nbsp;|&nbsp; "
                    "<b>Ref Wire/Hex Grille (K=1.0):</b> %10 CFM (-%11%)")
                .arg(m_op.q_cfm, 0, 'f', 1)
                .arg(m_op.q_m3h, 0, 'f', 1)
                .arg(m_op.flow_loss_pct, 0, 'f', 1)
                .arg(fan.max_cfm, 0, 'f', 1)
                .arg(m_op.dp_mmh2o, 0, 'f', 2)
                .arg(m_op.dp_pa, 0, 'f', 1)
                .arg(fan.effectiveAreaM2() * 1e4, 0, 'f', 1)
                .arg(m_op.darcy_a, 0, 'f', 2)
                .arg(m_op.forchheimer_b, 0, 'f', 2)
                .arg(m_op.ref_q_cfm, 0, 'f', 1)
                .arg(m_op.ref_loss_pct, 0, 'f', 1));
    }
}

void MainWindow::onStartSimulation() {
    if (!m_mesh_loaded) {
        QMessageBox::information(this, "No STL", "Please load an STL grille file first.");
        return;
    }
    if (m_running) return;

    runVoxelizePreview();

    std::vector<double> vels;
    {
        QStringList parts = m_vels_edit->text().split(',', Qt::SkipEmptyParts);
        for (const QString& s : parts) {
            bool ok = false;
            double v = s.trimmed().toDouble(&ok);
            if (ok && v > 0.01 && v < 30.0) vels.push_back(v);
        }
    }
    if (vels.empty()) {
        QMessageBox::warning(this, "Invalid Velocities", "Specify at least one positive velocity in m/s (e.g. 0.40, 0.80, 1.50).");
        return;
    }

    int dev_idx = std::clamp(m_device_combo->currentIndex(), 0, static_cast<int>(m_devices.size()) - 1);
    ComputeDevice dev = m_devices[dev_idx];
    int flow_dir = m_dir_combo->currentData().toInt();
    int max_steps = m_steps_spin->value();
    double u_lat = m_ulat_spin->value();
    bool full_bore = (m_domain_mode_combo->currentIndex() == 1);
    VoxelGrid grid_copy = m_grid;

    m_cfd_points.clear();
    m_points_table->setRowCount(0);
    m_op = OperatingPoint{};
    m_chart->setData(currentFanSpec(), m_op, m_cfd_points);
    m_slice_view->clearFlowSlice();
    m_cancel_flag.store(false);
    m_running = true;
    m_run_btn->setEnabled(false);
    m_stop_btn->setEnabled(true);
    m_voxelize_btn->setEnabled(false);
    m_progress->setValue(0);
    m_log_edit->appendPlainText(QString("== Starting CFD sweep (%1 velocities) on %2 ==")
                                    .arg(vels.size())
                                    .arg(QString::fromStdString(dev.name)));

    auto future = QtConcurrent::run([this, grid_copy, dev, vels, flow_dir, max_steps, u_lat, full_bore]() {
        const int n_pts = static_cast<int>(vels.size());
        for (int i = 0; i < n_pts; ++i) {
            if (m_cancel_flag.load()) {
                emit sigSweepFinished(true, QString());
                return;
            }
            LbmRunConfig rc;
            rc.U_phys = vels[i];
            rc.Vt_phys = 0.0;
            rc.flow_dir = flow_dir;
            rc.u_lat = u_lat;
            rc.max_steps = max_steps;
            rc.full_bore_mode = full_bore;

            LbmRunResult res = runLbmSimulation(
                grid_copy, rc, dev, m_cancel_flag,
                [this, i, n_pts](const LbmStepUpdate& upd) {
                    emit sigStepUpdate(i, n_pts, upd);
                },
                [this](const std::string& msg) {
                    emit sigLogLine(QString::fromStdString(msg));
                });

            if (res.cancelled) {
                emit sigSweepFinished(true, QString());
                return;
            }
            if (!res.ok) {
                emit sigSweepFinished(false, QString::fromStdString(res.error));
                return;
            }
            emit sigPointFinished(i, res);
        }
        emit sigSweepFinished(false, QString());
    });
    (void)future;
}

void MainWindow::onStopSimulation() {
    if (m_running) {
        m_cancel_flag.store(true);
        m_status_lbl->setText("Stopping after current step...");
    }
}

void MainWindow::onSavePng() {
    QString path = QFileDialog::getSaveFileName(
        this, "Save P-Q Chart", QDir::homePath() + "/pq_curve.png", "PNG Image (*.png)");
    if (!path.isEmpty()) {
        if (m_chart->savePng(path)) {
            m_status_lbl->setText("Saved chart to " + path);
        }
    }
}

void MainWindow::onExportMarkdown() {
    if (!m_op.valid) {
        QMessageBox::information(this, "No Results", "Run a CFD simulation first before exporting a report.");
        return;
    }
    QString path = QFileDialog::getSaveFileName(
        this, "Export Aerodynamic Report", QDir::homePath() + "/grille_cfd_report.md", "Markdown (*.md)");
    if (path.isEmpty()) return;

    FanSpec fan = currentFanSpec();
    std::ofstream ofs(path.toStdString());
    ofs << "# FanGrilleCFD Aerodynamic Analysis Report\n\n";
    ofs << "- **STL File:** `" << m_mesh.path << "`\n";
    ofs << "- **STL Dimensions:** " << m_mesh.sizeX() << " x " << m_mesh.sizeY() << " x " << m_mesh.sizeZ() << " mm\n";
    ofs << "- **3D Porosity:** " << (m_grid.porosity * 100.0) << "%\n";
    ofs << "- **Straight Z Line-of-Sight Open Area:** " << (m_grid.los_open_frac * 100.0) << "%\n";
    ofs << "- **Hydraulic Diameter (Dh):** " << m_grid.hydraulic_diam_mm << " mm\n";
    ofs << "- **CFD Resolution:** dx = " << m_grid.dx_mm << " mm (" << m_grid.nx << "x" << m_grid.ny << "x" << m_grid.nz << ")\n\n";
    ofs << "## Simulated CFD Points\n\n";
    ofs << "| U (m/s) | dP (Pa) | dP (mmH2O) | Loss Coeff K |\n|---:|---:|---:|---:|\n";
    for (const auto& p : m_cfd_points) {
        ofs << "| " << p.U_phys << " | " << p.dp_pa << " | " << (p.dp_pa / 9.80665) << " | " << p.K_loss << " |\n";
    }
    ofs << "\n**Darcy-Forchheimer Fit:** `dP(U) = " << m_op.darcy_a << " * U + " << m_op.forchheimer_b << " * U^2` [Pa]\n\n";
    ofs << "## Fan Operating Point (" << fan.name << ")\n\n";
    ofs << "- **Free Airflow:** " << fan.max_cfm << " CFM\n";
    ofs << "- **Max Static Pressure:** " << fan.max_mmh2o << " mmH2O\n";
    ofs << "- **Operating Airflow:** **" << m_op.q_cfm << " CFM** (" << m_op.q_m3h << " m3/h)\n";
    ofs << "- **Airflow Drop:** **-" << m_op.flow_loss_pct << "%**\n";
    ofs << "- **Operating Static Pressure:** " << m_op.dp_mmh2o << " mmH2O (" << m_op.dp_pa << " Pa)\n";
    ofs << "- **Reference Wire/Hex Grille (K=1.0):** " << m_op.ref_q_cfm << " CFM (-" << m_op.ref_loss_pct << "%)\n";
    m_status_lbl->setText("Exported report to " + path);
}
