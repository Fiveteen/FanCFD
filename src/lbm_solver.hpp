#pragma once

#include "stl_voxelizer.hpp"

#include <atomic>
#include <functional>
#include <string>
#include <vector>

struct ComputeDevice {
    bool is_opencl = false;
    int cl_platform_idx = -1;
    int cl_device_idx = -1;
    std::string name;
    std::string details;
};

struct LbmRunConfig {
    double U_phys = 0.8;      // m/s superficial face velocity
    double Vt_phys = 0.0;     // m/s tangential swirl component
    int flow_dir = +1;        // +1 (+Z) or -1 (-Z)
    double u_lat = 0.012;     // lattice Mach / inlet velocity
    int max_steps = 5000;
    double smagorinsky_Cs = 0.16;
    bool full_bore_mode = false;
};

struct LbmFlowSlice {
    int nx = 0;
    int nz = 0;
    // size = nx * nz: >= 0 is |u| / U_lat, < 0 (-1.0f) is solid
    std::vector<float> speed_norm;
    double u_max_norm = 1.0;
};

struct LbmStepUpdate {
    int step = 0;
    int max_steps = 0;
    double elapsed_sec = 0.0;
    double dp_pa = 0.0;
    double dp_mmh2o = 0.0;
    double u_ratio = 0.0;
    LbmFlowSlice xz_slice;
};

struct LbmRunResult {
    bool ok = false;
    bool cancelled = false;
    std::string error;
    double U_phys = 0.0;
    double Vt_phys = 0.0;
    int flow_dir = +1;
    double dp_pa = 0.0;
    double dp_mmh2o = 0.0;
    double K_loss = 0.0;
    double elapsed_sec = 0.0;
    LbmFlowSlice final_xz_slice;
};

std::vector<ComputeDevice> enumerateComputeDevices();

LbmRunResult runLbmSimulation(
    const VoxelGrid& grid,
    const LbmRunConfig& cfg,
    const ComputeDevice& dev,
    std::atomic<bool>& cancel_flag,
    const std::function<void(const LbmStepUpdate&)>& on_progress,
    const std::function<void(const std::string&)>& on_log
);
