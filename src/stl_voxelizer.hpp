#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

struct Triangle {
    std::array<float, 3> v0;
    std::array<float, 3> v1;
    std::array<float, 3> v2;
};

struct StlMesh {
    std::string path;
    std::vector<Triangle> tris;
    std::array<double, 3> min_b{0, 0, 0};
    std::array<double, 3> max_b{0, 0, 0};
    double volume_mm3 = 0.0;
    double area_mm2 = 0.0;

    bool load(const std::string& filepath, std::string& err_out);
    double sizeX() const { return max_b[0] - min_b[0]; }
    double sizeY() const { return max_b[1] - min_b[1]; }
    double sizeZ() const { return max_b[2] - min_b[2]; }
};

enum class DomainMode {
    PeriodicUnitCell = 0,
    FullBore = 1
};

struct VoxelConfig {
    DomainMode mode = DomainMode::PeriodicUnitCell;
    double dx_mm = 0.125;
    double cell_width_mm = 22.0;   // Used for PeriodicUnitCell
    double cell_height_mm = 22.0;  // Used for PeriodicUnitCell
    double offset_x_mm = 0.0;      // Center offset relative to mesh center
    double offset_y_mm = 0.0;
    double bore_diam_mm = 114.0;   // Used for FullBore
    double hub_diam_mm = 0.0;      // Optional hub block in FullBore
};

struct VoxelGrid {
    int nx = 0;
    int ny = 0;
    int nz = 0;
    double dx_mm = 0.125;
    // solid[ (x * ny + y) * nz + z ] : 1 = solid, 0 = fluid
    std::vector<uint8_t> solid;

    // Geometry diagnostics (excluding outer shroud mask in FullBore)
    double porosity = 0.0;         // 0..1
    double los_open_frac = 0.0;    // Straight-line-of-sight Z open area (0..1)
    double min_z_open_frac = 0.0;  // Minimum open fraction in any Z slice
    double wetted_area_mm2 = 0.0;
    double void_vol_mm3 = 0.0;
    double hydraulic_diam_mm = 0.0;
    int active_columns = 0;

    uint8_t at(int x, int y, int z) const {
        return solid[(static_cast<size_t>(x) * ny + y) * nz + z];
    }
};

VoxelGrid voxelizeStl(const StlMesh& mesh, const VoxelConfig& cfg);
