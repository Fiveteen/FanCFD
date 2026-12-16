#include "stl_voxelizer.hpp"

#include <algorithm>
#include <cmath>
#include <cctype>
#include <cstring>
#include <fstream>
#include <sstream>
#include <omp.h>

namespace {

inline double triArea(const Triangle& t) {
    double ax = t.v1[0] - t.v0[0], ay = t.v1[1] - t.v0[1], az = t.v1[2] - t.v0[2];
    double bx = t.v2[0] - t.v0[0], by = t.v2[1] - t.v0[1], bz = t.v2[2] - t.v0[2];
    double cx = ay * bz - az * by;
    double cy = az * bx - ax * bz;
    double cz = ax * by - ay * bx;
    return 0.5 * std::sqrt(cx * cx + cy * cy + cz * cz);
}

inline double triSignedVol6(const Triangle& t) {
    double x0 = t.v0[0], y0 = t.v0[1], z0 = t.v0[2];
    double x1 = t.v1[0], y1 = t.v1[1], z1 = t.v1[2];
    double x2 = t.v2[0], y2 = t.v2[1], z2 = t.v2[2];
    return x0 * (y1 * z2 - z1 * y2)
         - y0 * (x1 * z2 - z1 * x2)
         + z0 * (x1 * y2 - y1 * x2);
}

} // namespace

bool StlMesh::load(const std::string& filepath, std::string& err_out) {
    std::ifstream ifs(filepath, std::ios::binary | std::ios::ate);
    if (!ifs) {
        err_out = "Не удалось открыть STL-файл: " + filepath;
        return false;
    }
    const std::streamsize fsize = ifs.tellg();
    if (fsize < 84) {
        err_out = "Файл слишком мал для корректного STL";
        return false;
    }
    ifs.seekg(0, std::ios::beg);

    std::vector<uint8_t> buf(static_cast<size_t>(fsize));
    if (!ifs.read(reinterpret_cast<char*>(buf.data()), fsize)) {
        err_out = "Ошибка чтения STL-файла";
        return false;
    }

    uint32_t n_tri_bin = 0;
    std::memcpy(&n_tri_bin, buf.data() + 80, sizeof(uint32_t));
    const size_t expected_bin_size = 84ULL + 50ULL * static_cast<size_t>(n_tri_bin);

    tris.clear();
    if (expected_bin_size == static_cast<size_t>(fsize)) {
        // Binary STL
        tris.resize(n_tri_bin);
        const uint8_t* ptr = buf.data() + 84;
        for (uint32_t i = 0; i < n_tri_bin; ++i) {
            // Skip 12-byte normal; memcpy avoids misaligned pointer UB (50-byte stride)
            float f[9];
            std::memcpy(f, ptr + 12, sizeof(f));
            tris[i].v0 = {f[0], f[1], f[2]};
            tris[i].v1 = {f[3], f[4], f[5]};
            tris[i].v2 = {f[6], f[7], f[8]};
            ptr += 50;
        }
    } else {
        // ASCII STL fallback
        std::string text(reinterpret_cast<const char*>(buf.data()), buf.size());
        std::istringstream iss(text);
        std::string tok;
        std::vector<std::array<float, 3>> verts;
        verts.reserve(3);
        while (iss >> tok) {
            if (tok == "vertex") {
                float x = 0, y = 0, z = 0;
                if (iss >> x >> y >> z) {
                    verts.push_back({x, y, z});
                    if (verts.size() == 3) {
                        tris.push_back({verts[0], verts[1], verts[2]});
                        verts.clear();
                    }
                }
            }
        }
        if (tris.empty()) {
            err_out = "Неподдерживаемый или повреждённый формат STL (ожидался Binary или ASCII)";
            return false;
        }
    }

    path = filepath;
    min_b = {1e30, 1e30, 1e30};
    max_b = {-1e30, -1e30, -1e30};
    double vol6 = 0.0;
    double area = 0.0;
    for (const auto& t : tris) {
        for (const auto& v : {t.v0, t.v1, t.v2}) {
            for (int k = 0; k < 3; ++k) {
                if (v[k] < min_b[k]) min_b[k] = v[k];
                if (v[k] > max_b[k]) max_b[k] = v[k];
            }
        }
        vol6 += triSignedVol6(t);
        area += triArea(t);
    }
    volume_mm3 = std::abs(vol6) / 6.0;
    area_mm2 = area;
    return true;
}

VoxelGrid voxelizeStl(const StlMesh& mesh, const VoxelConfig& cfg) {
    VoxelGrid grid;
    grid.dx_mm = cfg.dx_mm;

    const double cx_mesh = 0.5 * (mesh.min_b[0] + mesh.max_b[0]);
    const double cy_mesh = 0.5 * (mesh.min_b[1] + mesh.max_b[1]);
    const double cz_x = cx_mesh + cfg.offset_x_mm;
    const double cz_y = cy_mesh + cfg.offset_y_mm;

    double dom_w = (cfg.mode == DomainMode::PeriodicUnitCell) ? cfg.cell_width_mm : cfg.bore_diam_mm;
    double dom_h = (cfg.mode == DomainMode::PeriodicUnitCell) ? cfg.cell_height_mm : cfg.bore_diam_mm;
    double dom_z = std::max(0.5, mesh.sizeZ());

    grid.nx = std::max(8, static_cast<int>(std::round(dom_w / cfg.dx_mm)));
    grid.ny = std::max(8, static_cast<int>(std::round(dom_h / cfg.dx_mm)));
    grid.nz = std::max(4, static_cast<int>(std::round(dom_z / cfg.dx_mm)));

    const double x0 = cz_x - 0.5 * grid.nx * cfg.dx_mm;
    const double y0 = cz_y - 0.5 * grid.ny * cfg.dx_mm;
    const double z0 = mesh.min_b[2];

    const size_t total = static_cast<size_t>(grid.nx) * grid.ny * grid.nz;
    grid.solid.assign(total, 0);

    // 2D spatial grid binning of triangles in XY over [0..nx) x [0..ny)
    const int bin_count = grid.nx * grid.ny;
    std::vector<std::vector<uint32_t>> bins(bin_count);
    const double inv_dx = 1.0 / cfg.dx_mm;

    for (uint32_t ti = 0; ti < static_cast<uint32_t>(mesh.tris.size()); ++ti) {
        const auto& t = mesh.tris[ti];
        double minx = std::min({t.v0[0], t.v1[0], t.v2[0]});
        double maxx = std::max({t.v0[0], t.v1[0], t.v2[0]});
        double miny = std::min({t.v0[1], t.v1[1], t.v2[1]});
        double maxy = std::max({t.v0[1], t.v1[1], t.v2[1]});

        int ix0 = std::max(0, static_cast<int>(std::floor((minx - x0) * inv_dx)));
        int ix1 = std::min(grid.nx - 1, static_cast<int>(std::floor((maxx - x0) * inv_dx)));
        int iy0 = std::max(0, static_cast<int>(std::floor((miny - y0) * inv_dx)));
        int iy1 = std::min(grid.ny - 1, static_cast<int>(std::floor((maxy - y0) * inv_dx)));

        if (ix0 > ix1 || iy0 > iy1) continue;
        for (int ix = ix0; ix <= ix1; ++ix) {
            for (int iy = iy0; iy <= iy1; ++iy) {
                bins[ix * grid.ny + iy].push_back(ti);
            }
        }
    }

    const double r_bore = 0.5 * cfg.bore_diam_mm;
    const double r_hub = 0.5 * cfg.hub_diam_mm;

    // Slight irrational ray jitter within sub-micron prevents exact edge/vertex coincidences
    const double eps_jx = 1.37e-5 * cfg.dx_mm;
    const double eps_jy = 2.91e-5 * cfg.dx_mm;

    std::vector<uint8_t> col_in_bore(grid.nx * grid.ny, 1);

    #pragma omp parallel for collapse(2) schedule(dynamic, 16)
    for (int ix = 0; ix < grid.nx; ++ix) {
        for (int iy = 0; iy < grid.ny; ++iy) {
            const double px = x0 + (ix + 0.5) * cfg.dx_mm + eps_jx;
            const double py = y0 + (iy + 0.5) * cfg.dx_mm + eps_jy;

            if (cfg.mode == DomainMode::FullBore) {
                double dx_c = (x0 + (ix + 0.5) * cfg.dx_mm) - cz_x;
                double dy_c = (y0 + (iy + 0.5) * cfg.dx_mm) - cz_y;
                double r = std::sqrt(dx_c * dx_c + dy_c * dy_c);
                if (r > r_bore || (r_hub > 0.0 && r < r_hub)) {
                    col_in_bore[ix * grid.ny + iy] = 0;
                    for (int iz = 0; iz < grid.nz; ++iz) {
                        grid.solid[(static_cast<size_t>(ix) * grid.ny + iy) * grid.nz + iz] = 1;
                    }
                    continue;
                }
            }

            const auto& tri_list = bins[ix * grid.ny + iy];
            if (tri_list.empty()) continue;

            std::vector<double> z_hits;
            z_hits.reserve(16);

            for (uint32_t ti : tri_list) {
                const auto& t = mesh.tris[ti];
                const double ax = static_cast<double>(t.v0[0]) - px;
                const double ay = static_cast<double>(t.v0[1]) - py;
                const double bx = static_cast<double>(t.v1[0]) - px;
                const double by = static_cast<double>(t.v1[1]) - py;
                const double cx = static_cast<double>(t.v2[0]) - px;
                const double cy = static_cast<double>(t.v2[1]) - py;

                // 2D edge cross-products around (px, py)
                const double e0 = bx * cy - by * cx; // opposite A
                const double e1 = cx * ay - cy * ax; // opposite B
                const double e2 = ax * by - ay * bx; // opposite C
                const double det = e0 + e1 + e2;
                if (std::abs(det) < 1e-14) continue; // Vertical / degenerate in XY

                if ((e0 >= 0.0 && e1 >= 0.0 && e2 >= 0.0) ||
                    (e0 <= 0.0 && e1 <= 0.0 && e2 <= 0.0)) {
                    const double inv = 1.0 / det;
                    const double z_hit = (e0 * t.v0[2] + e1 * t.v1[2] + e2 * t.v2[2]) * inv;
                    z_hits.push_back(z_hit);
                }
            }

            if (z_hits.size() < 2) continue;
            std::sort(z_hits.begin(), z_hits.end());

            // Parity fill between consecutive pairs (2k, 2k+1)
            const size_t n_pairs = z_hits.size() / 2;
            for (size_t p = 0; p < n_pairs; ++p) {
                double z_enter = z_hits[2 * p];
                double z_exit  = z_hits[2 * p + 1];
                int iz_start = std::max(0, static_cast<int>(std::ceil((z_enter - z0) * inv_dx - 0.5)));
                int iz_end   = std::min(grid.nz - 1, static_cast<int>(std::floor((z_exit - z0) * inv_dx - 0.5)));
                for (int iz = iz_start; iz <= iz_end; ++iz) {
                    grid.solid[(static_cast<size_t>(ix) * grid.ny + iy) * grid.nz + iz] = 1;
                }
            }
        }
    }

    // Compute geometry metrics inside active columns
    long long fluid_voxels = 0;
    long long total_active_voxels = 0;
    long long los_open_cols = 0;
    int active_cols = 0;
    long long wetted_faces = 0;

    std::vector<long long> z_fluid_counts(grid.nz, 0);

    for (int ix = 0; ix < grid.nx; ++ix) {
        for (int iy = 0; iy < grid.ny; ++iy) {
            if (!col_in_bore[ix * grid.ny + iy]) continue;
            active_cols++;
            bool any_solid_in_col = false;
            for (int iz = 0; iz < grid.nz; ++iz) {
                total_active_voxels++;
                uint8_t s = grid.at(ix, iy, iz);
                if (!s) {
                    fluid_voxels++;
                    z_fluid_counts[iz]++;
                    // Count exposed faces to solid neighbors (or periodic in UnitCell)
                    const int dxn[6] = {1, -1, 0, 0, 0, 0};
                    const int dyn[6] = {0, 0, 1, -1, 0, 0};
                    const int dzn[6] = {0, 0, 0, 0, 1, -1};
                    for (int d = 0; d < 6; ++d) {
                        int nx2 = ix + dxn[d];
                        int ny2 = iy + dyn[d];
                        int nz2 = iz + dzn[d];
                        if (cfg.mode == DomainMode::PeriodicUnitCell) {
                            nx2 = (nx2 + grid.nx) % grid.nx;
                            ny2 = (ny2 + grid.ny) % grid.ny;
                        }
                        if (nx2 >= 0 && nx2 < grid.nx && ny2 >= 0 && ny2 < grid.ny && nz2 >= 0 && nz2 < grid.nz) {
                            if (grid.at(nx2, ny2, nz2)) wetted_faces++;
                        }
                    }
                } else {
                    any_solid_in_col = true;
                }
            }
            if (!any_solid_in_col) los_open_cols++;
        }
    }

    grid.active_columns = active_cols;
    if (total_active_voxels > 0 && active_cols > 0) {
        grid.porosity = static_cast<double>(fluid_voxels) / static_cast<double>(total_active_voxels);
        grid.los_open_frac = static_cast<double>(los_open_cols) / static_cast<double>(active_cols);
        long long min_zf = *std::min_element(z_fluid_counts.begin(), z_fluid_counts.end());
        grid.min_z_open_frac = static_cast<double>(min_zf) / static_cast<double>(active_cols);
        double cell_vol = cfg.dx_mm * cfg.dx_mm * cfg.dx_mm;
        double face_area = cfg.dx_mm * cfg.dx_mm;
        grid.void_vol_mm3 = static_cast<double>(fluid_voxels) * cell_vol;
        grid.wetted_area_mm2 = static_cast<double>(wetted_faces) * face_area;
        if (grid.wetted_area_mm2 > 0.0) {
            grid.hydraulic_diam_mm = 4.0 * grid.void_vol_mm3 / grid.wetted_area_mm2;
        }
    }

    return grid;
}
