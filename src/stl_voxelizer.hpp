#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

/// Треугольник полигональной сетки STL (координаты вершин в миллиметрах).
struct Triangle {
    std::array<float, 3> v0;
    std::array<float, 3> v1;
    std::array<float, 3> v2;
};

/// Загруженная 3D-модель решётки из STL-файла и её геометрические границы.
struct StlMesh {
    std::string path;                   ///< Путь к исходному STL-файлу
    std::vector<Triangle> tris;         ///< Список треугольников модели
    std::array<double, 3> min_b{0, 0, 0}; ///< Минимальные координаты AABB (мм)
    std::array<double, 3> max_b{0, 0, 0}; ///< Максимальные координаты AABB (мм)
    double volume_mm3 = 0.0;            ///< Объём твёрдого тела модели (мм³)
    double area_mm2 = 0.0;              ///< Суммарная площадь поверхности (мм²)

    /// Загружает бинарный или текстовый (ASCII) STL-файл и вычисляет габариты/объём.
    bool load(const std::string& filepath, std::string& err_out);
    double sizeX() const { return max_b[0] - min_b[0]; }
    double sizeY() const { return max_b[1] - min_b[1]; }
    double sizeZ() const { return max_b[2] - min_b[2]; }
};

/// Режим расчётной области при вокселизации STL.
enum class DomainMode {
    PeriodicUnitCell = 0, ///< Периодическая ячейка (высокое разрешение, периодические границы X/Y)
    FullBore = 1          ///< Полное круглое окно вентилятора (непериодическая область с маской обечайки/ступицы)
};

/// Параметры вокселизации 3D-геометрии STL в регулярную расчётную сетку.
struct VoxelConfig {
    DomainMode mode = DomainMode::PeriodicUnitCell; ///< Режим расчётной области
    double dx_mm = 0.150;          ///< Размер вокселя (шаг сетки), мм
    double cell_width_mm = 22.0;   ///< Ширина вырезаемого периодического блока по X, мм (для PeriodicUnitCell)
    double cell_height_mm = 22.0;  ///< Высота вырезаемого периодического блока по Y, мм (для PeriodicUnitCell)
    double offset_x_mm = 0.0;      ///< Смещение центра вырезки по X относительно центра STL, мм
    double offset_y_mm = 0.0;      ///< Смещение центра вырезки по Y относительно центра STL, мм
    double bore_diam_mm = 114.0;   ///< Диаметр проходного окна вентилятора, мм (для FullBore)
    double hub_diam_mm = 0.0;      ///< Диаметр центральной ступицы крыльчатки, мм (0 = без блокировки ступицы)
};

/// 3D-воксельная сетка и вычисленные геометрические характеристики продуваемости.
struct VoxelGrid {
    int nx = 0;                 ///< Число ячеек по оси X
    int ny = 0;                 ///< Число ячеек по оси Y
    int nz = 0;                 ///< Число ячеек по оси Z (толщина решётки)
    double dx_mm = 0.150;       ///< Шаг сетки, мм
    /// Массив заполнения: solid[(x * ny + y) * nz + z], 1 = твёрдое тело, 0 = воздух
    std::vector<uint8_t> solid;

    // Геометрические характеристики (в пределах активной области продува)
    double porosity = 0.0;          ///< Объёмная 3D-пористость (доля пустоты, 0..1)
    double los_open_frac = 0.0;     ///< Прямая продуваемость (доля прямых просветов по оси Z, 0..1)
    double min_z_open_frac = 0.0;   ///< Минимальная открытая площадь в самом узком Z-слое (0..1)
    double wetted_area_mm2 = 0.0;   ///< Смоченная (обдуваемая) площадь внутренних стенок, мм²
    double void_vol_mm3 = 0.0;      ///< Объём воздушных каналов, мм³
    double hydraulic_diam_mm = 0.0; ///< Гидравлический диаметр каналов Dh = 4*V/S, мм
    int active_columns = 0;         ///< Число активных столбцов в зоне проёма

    uint8_t at(int x, int y, int z) const {
        return solid[(static_cast<size_t>(x) * ny + y) * nz + z];
    }
};

/// Преобразует полигональную STL-сетку в 3D-воксельную область и рассчитывает геометрические метрики.
VoxelGrid voxelizeStl(const StlMesh& mesh, const VoxelConfig& cfg);
