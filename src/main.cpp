#include "fan_curve.hpp"
#include "lbm_solver.hpp"
#include "main_window.hpp"
#include "stl_voxelizer.hpp"

#include <QApplication>
#include <QStyleFactory>
#include <atomic>
#include <cstdio>
#include <string>
#include <vector>

namespace {

/// Консольный тест полного пайплайна (STL -> вокселизация -> GPU/CPU LBM -> рабочая точка P-Q).
int runSmokeTest(const std::string& stl_path) {
    StlMesh mesh;
    std::string err;
    if (!mesh.load(stl_path, err)) {
        std::fprintf(stderr, "Ошибка загрузки STL: %s\n", err.c_str());
        return 1;
    }
    std::printf("STL загружен: %zu треугольников, %.2fx%.2fx%.2f мм, объём=%.1f мм^3\n",
                mesh.tris.size(), mesh.sizeX(), mesh.sizeY(), mesh.sizeZ(), mesh.volume_mm3);

    VoxelConfig vc;
    vc.mode = DomainMode::PeriodicUnitCell;
    vc.dx_mm = 0.20;
    vc.cell_width_mm = 22.0;
    vc.cell_height_mm = 22.0;
    VoxelGrid grid = voxelizeStl(mesh, vc);
    std::printf("Вокселизация: %dx%dx%d, пористость=%.2f%%, прямой просвет Z=%.2f%%, Dh=%.3f мм\n",
                grid.nx, grid.ny, grid.nz, grid.porosity * 100.0,
                grid.los_open_frac * 100.0, grid.hydraulic_diam_mm);

    auto devs = enumerateComputeDevices();
    for (size_t i = 0; i < devs.size(); ++i) {
        std::printf("Устройство[%zu]: %s (%s)\n", i, devs[i].name.c_str(), devs[i].details.c_str());
    }

    std::atomic<bool> cancel{false};
    std::vector<CfdPoint> pts;
    for (double U : {0.40, 0.80, 1.50}) {
        LbmRunConfig rc;
        rc.U_phys = U;
        rc.flow_dir = +1;
        rc.u_lat = 0.012;
        rc.max_steps = 3000;
        LbmRunResult res = runLbmSimulation(
            grid, rc, devs[0], cancel, nullptr,
            [](const std::string& msg) { std::printf("%s\n", msg.c_str()); });
        if (!res.ok) {
            std::fprintf(stderr, "Ошибка симуляции: %s\n", res.error.c_str());
            return 2;
        }
        std::printf("-> U=%.2f м/с: dP=%.2f Па (%.2f мм H2O), K=%.2f (%.1f с)\n",
                    res.U_phys, res.dp_pa, res.dp_mmh2o, res.K_loss, res.elapsed_sec);
        pts.push_back({res.U_phys, res.dp_pa, res.K_loss});
    }

    double a = 0, b = 0;
    fitDarcyForchheimer(pts, a, b);
    FanSpec fan = defaultFanPresets()[0];
    OperatingPoint op = solveOperatingPoint(fan, a, b);
    std::printf("Дарси-Форхгеймер: dP(U) = %.2f*U + %.2f*U^2 Па\n", a, b);
    std::printf("Вентилятор [%s]: %.1f CFM (-%.1f%%) @ %.2f мм H2O (%.1f Па)\n",
                fan.name.c_str(), op.q_cfm, op.flow_loss_pct, op.dp_mmh2o, op.dp_pa);
    return 0;
}

} // namespace

int main(int argc, char* argv[]) {
    if (argc >= 3 && std::string(argv[1]) == "--smoke-test") {
        return runSmokeTest(argv[2]);
    }

    QApplication app(argc, argv);
    app.setApplicationName("FanGrilleCFD");
    app.setOrganizationName("Fiveteen");
    if (QStyleFactory::keys().contains("Fusion")) {
        app.setStyle("Fusion");
    }

    QString initial_stl;
    if (argc >= 2 && std::string(argv[1]).rfind("--", 0) != 0) {
        initial_stl = QString::fromLocal8Bit(argv[1]);
    }

    MainWindow win(initial_stl);
    if (argc >= 2 && std::string(argv[1]) == "--offscreen-gui-test") {
        if (argc >= 3) win.loadStlFile(QString::fromLocal8Bit(argv[2]));
        win.show();
        app.processEvents();
        return 0;
    }

    win.show();
    return app.exec();
}
