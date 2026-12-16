#pragma once

#include "stl_voxelizer.hpp"

#include <atomic>
#include <functional>
#include <string>
#include <vector>

/// Описание доступного вычислительного устройства (GPU OpenCL или CPU OpenMP).
struct ComputeDevice {
    bool is_opencl = false;    ///< true — видеокарта/ускоритель OpenCL, false — CPU OpenMP
    int cl_platform_idx = -1;  ///< Индекс платформы OpenCL
    int cl_device_idx = -1;    ///< Индекс устройства OpenCL внутри платформы
    std::string name;          ///< Отображаемое имя устройства
    std::string details;       ///< Сведения о драйвере, числе блоков (CU) и объёме памяти
};

/// Параметры одного расчёта методом решёточных уравнений Больцмана (LBM D3Q19).
struct LbmRunConfig {
    double U_phys = 0.8;        ///< Физическая скорость потока на входе (м/с)
    double Vt_phys = 0.0;       ///< Тангенциальная составляющая закрутки потока от крыльчатки (м/с)
    int flow_dir = +1;          ///< Направление продува: +1 (+Z, вперёд) или -1 (-Z, в обратную сторону)
    double u_lat = 0.012;       ///< Безразмерная решёточная скорость на входе (число Маха LBM)
    int max_steps = 4500;       ///< Количество шагов итерации по времени для одной скорости
    double smagorinsky_Cs = 0.16; ///< Константа подсеточной турбулентности Смагоринского (LES)
    bool full_bore_mode = false;  ///< Режим полной апертуры вентилятора (без периодичности)
};

/// 2D-срез поля скоростей в плоскости XZ (середина по Y) для живой визуализации.
struct LbmFlowSlice {
    int nx = 0;                     ///< Число узлов по X
    int nz = 0;                     ///< Число узлов по Z (с учётом входного и выходного буферов)
    /// Нормированная скорость |u|/U_in для воздуха (>= 0) или -1.0f для твёрдой стенки
    std::vector<float> speed_norm;
    double u_max_norm = 1.0;        ///< Максимальное зафиксированное ускорение потока |u|/U_in
};

/// Промежуточное состояние симуляции для обновления прогресса и поля скоростей в GUI.
struct LbmStepUpdate {
    int step = 0;
    int max_steps = 0;
    double elapsed_sec = 0.0;
    double dp_pa = 0.0;        ///< Текущий перепад давления, Па
    double dp_mmh2o = 0.0;     ///< Текущий перепад давления, мм вод. ст.
    double u_ratio = 0.0;      ///< Баланс расхода u_out / u_in (при сходимости -> ~1.0)
    LbmFlowSlice xz_slice;     ///< Текущий срез поля скоростей
};

/// Итоговый результат CFD-продувки для одной входной скорости.
struct LbmRunResult {
    bool ok = false;
    bool cancelled = false;
    std::string error;
    double U_phys = 0.0;       ///< Скорость на входе, м/с
    double Vt_phys = 0.0;      ///< Скорость закрутки, м/с
    int flow_dir = +1;         ///< Направление продува (+1 / -1)
    double dp_pa = 0.0;        ///< Установившийся перепад давления, Па
    double dp_mmh2o = 0.0;     ///< Установившийся перепад давления, мм вод. ст.
    double K_loss = 0.0;       ///< Безразмерный коэффициент сопротивления K = dP / (0.5 * rho * U^2)
    double elapsed_sec = 0.0;  ///< Затраченное время, с
    LbmFlowSlice final_xz_slice;
};

/// Возвращает список всех найденных GPU (OpenCL) и резервный многопоточный CPU OpenMP.
std::vector<ComputeDevice> enumerateComputeDevices();

/// Запускает 3D LBM CFD-симуляцию обтекания воксельной сетки на выбранном устройстве.
LbmRunResult runLbmSimulation(
    const VoxelGrid& grid,
    const LbmRunConfig& cfg,
    const ComputeDevice& dev,
    std::atomic<bool>& cancel_flag,
    const std::function<void(const LbmStepUpdate&)>& on_progress,
    const std::function<void(const std::string&)>& on_log
);
