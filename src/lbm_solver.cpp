#include "lbm_solver.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <omp.h>

namespace {

// Minimal OpenCL ABI definitions via dlopen (no external CL/cl.h dependency)
typedef int32_t cl_int;
typedef uint32_t cl_uint;
typedef uint64_t cl_ulong;
typedef uint64_t cl_bitfield;
typedef void* cl_platform_id;
typedef void* cl_device_id;
typedef void* cl_context;
typedef void* cl_command_queue;
typedef void* cl_mem;
typedef void* cl_program;
typedef void* cl_kernel;
typedef void* cl_event;

constexpr cl_bitfield CL_DEVICE_TYPE_ALL = 0xFFFFFFFF;
constexpr cl_uint CL_PLATFORM_NAME = 0x0902;
constexpr cl_uint CL_DEVICE_TYPE = 0x1000;
constexpr cl_uint CL_DEVICE_MAX_COMPUTE_UNITS = 0x1002;
constexpr cl_uint CL_DEVICE_GLOBAL_MEM_SIZE = 0x101F;
constexpr cl_uint CL_DEVICE_NAME = 0x102B;
constexpr cl_uint CL_PROGRAM_BUILD_LOG = 0x1183;
constexpr cl_bitfield CL_MEM_READ_WRITE = (1 << 0);
constexpr cl_bitfield CL_MEM_READ_ONLY = (1 << 2);
constexpr cl_bitfield CL_MEM_COPY_HOST_PTR = (1 << 5);
constexpr cl_uint CL_TRUE = 1;

struct OclApi {
    void* lib = nullptr;
    cl_int (*clGetPlatformIDs)(cl_uint, cl_platform_id*, cl_uint*) = nullptr;
    cl_int (*clGetPlatformInfo)(cl_platform_id, cl_uint, size_t, void*, size_t*) = nullptr;
    cl_int (*clGetDeviceIDs)(cl_platform_id, cl_bitfield, cl_uint, cl_device_id*, cl_uint*) = nullptr;
    cl_int (*clGetDeviceInfo)(cl_device_id, cl_uint, size_t, void*, size_t*) = nullptr;
    cl_context (*clCreateContext)(const intptr_t*, cl_uint, const cl_device_id*, void(*)(const char*, const void*, size_t, void*), void*, cl_int*) = nullptr;
    cl_command_queue (*clCreateCommandQueueWithProperties)(cl_context, cl_device_id, const cl_ulong*, cl_int*) = nullptr;
    cl_command_queue (*clCreateCommandQueue)(cl_context, cl_device_id, cl_ulong, cl_int*) = nullptr;
    cl_program (*clCreateProgramWithSource)(cl_context, cl_uint, const char**, const size_t*, cl_int*) = nullptr;
    cl_int (*clBuildProgram)(cl_program, cl_uint, const cl_device_id*, const char*, void(*)(cl_program, void*), void*) = nullptr;
    cl_int (*clGetProgramBuildInfo)(cl_program, cl_device_id, cl_uint, size_t, void*, size_t*) = nullptr;
    cl_kernel (*clCreateKernel)(cl_program, const char*, cl_int*) = nullptr;
    cl_mem (*clCreateBuffer)(cl_context, cl_bitfield, size_t, void*, cl_int*) = nullptr;
    cl_int (*clSetKernelArg)(cl_kernel, cl_uint, size_t, const void*) = nullptr;
    cl_int (*clEnqueueNDRangeKernel)(cl_command_queue, cl_kernel, cl_uint, const size_t*, const size_t*, const size_t*, cl_uint, const cl_event*, cl_event*) = nullptr;
    cl_int (*clEnqueueReadBuffer)(cl_command_queue, cl_mem, cl_uint, size_t, size_t, void*, cl_uint, const cl_event*, cl_event*) = nullptr;
    cl_int (*clFinish)(cl_command_queue) = nullptr;
    cl_int (*clReleaseMemObject)(cl_mem) = nullptr;
    cl_int (*clReleaseKernel)(cl_kernel) = nullptr;
    cl_int (*clReleaseProgram)(cl_program) = nullptr;
    cl_int (*clReleaseCommandQueue)(cl_command_queue) = nullptr;
    cl_int (*clReleaseContext)(cl_context) = nullptr;

    bool load() {
        const char* candidates[] = {"libOpenCL.so.1", "libOpenCL.so"};
        for (const char* c : candidates) {
            lib = dlopen(c, RTLD_NOW);
            if (lib) break;
        }
        if (!lib) return false;
        auto sym = [&](auto& fn, const char* name) {
            fn = reinterpret_cast<std::decay_t<decltype(fn)>>(dlsym(lib, name));
        };
        sym(clGetPlatformIDs, "clGetPlatformIDs");
        sym(clGetPlatformInfo, "clGetPlatformInfo");
        sym(clGetDeviceIDs, "clGetDeviceIDs");
        sym(clGetDeviceInfo, "clGetDeviceInfo");
        sym(clCreateContext, "clCreateContext");
        sym(clCreateCommandQueueWithProperties, "clCreateCommandQueueWithProperties");
        sym(clCreateCommandQueue, "clCreateCommandQueue");
        sym(clCreateProgramWithSource, "clCreateProgramWithSource");
        sym(clBuildProgram, "clBuildProgram");
        sym(clGetProgramBuildInfo, "clGetProgramBuildInfo");
        sym(clCreateKernel, "clCreateKernel");
        sym(clCreateBuffer, "clCreateBuffer");
        sym(clSetKernelArg, "clSetKernelArg");
        sym(clEnqueueNDRangeKernel, "clEnqueueNDRangeKernel");
        sym(clEnqueueReadBuffer, "clEnqueueReadBuffer");
        sym(clFinish, "clFinish");
        sym(clReleaseMemObject, "clReleaseMemObject");
        sym(clReleaseKernel, "clReleaseKernel");
        sym(clReleaseProgram, "clReleaseProgram");
        sym(clReleaseCommandQueue, "clReleaseCommandQueue");
        sym(clReleaseContext, "clReleaseContext");
        return clGetPlatformIDs && clGetDeviceIDs && clCreateContext && clCreateProgramWithSource &&
               clBuildProgram && clCreateKernel && clCreateBuffer && clSetKernelArg &&
               clEnqueueNDRangeKernel && clEnqueueReadBuffer && clFinish;
    }

    ~OclApi() {
        if (lib) dlclose(lib);
    }
};

constexpr int cx[19] = { 0,  1,-1, 0, 0, 0, 0,  1,-1, 1,-1, 1,-1, 1,-1, 0, 0, 0, 0 };
constexpr int cy[19] = { 0,  0, 0, 1,-1, 0, 0,  1, 1,-1,-1, 0, 0, 0, 0, 1,-1, 1,-1 };
constexpr int cz[19] = { 0,  0, 0, 0, 0, 1,-1,  0, 0, 0, 0, 1, 1,-1,-1, 1, 1,-1,-1 };
constexpr int opp[19]= { 0,  2, 1, 4, 3, 6, 5, 10, 9, 8, 7,14,13,12,11,18,17,16,15 };
constexpr double w19[19] = {
    1.0/3.0,
    1.0/18.0, 1.0/18.0, 1.0/18.0, 1.0/18.0, 1.0/18.0, 1.0/18.0,
    1.0/36.0, 1.0/36.0, 1.0/36.0, 1.0/36.0, 1.0/36.0, 1.0/36.0,
    1.0/36.0, 1.0/36.0, 1.0/36.0, 1.0/36.0, 1.0/36.0, 1.0/36.0
};

static const char* OCL_KERNEL_SRC = R"CLC(
__constant int cx[19] = { 0,  1,-1, 0, 0, 0, 0,  1,-1, 1,-1, 1,-1, 1,-1, 0, 0, 0, 0 };
__constant int cy[19] = { 0,  0, 0, 1,-1, 0, 0,  1, 1,-1,-1, 0, 0, 0, 0, 1,-1, 1,-1 };
__constant int cz[19] = { 0,  0, 0, 0, 0, 1,-1,  0, 0, 0, 0, 1, 1,-1,-1, 1, 1,-1,-1 };
__constant int opp[19]= { 0,  2, 1, 4, 3, 6, 5, 10, 9, 8, 7,14,13,12,11,18,17,16,15 };
__constant float w[19] = {
    0.3333333333f,
    0.0555555556f, 0.0555555556f, 0.0555555556f, 0.0555555556f, 0.0555555556f, 0.0555555556f,
    0.0277777778f, 0.0277777778f, 0.0277777778f, 0.0277777778f, 0.0277777778f, 0.0277777778f,
    0.0277777778f, 0.0277777778f, 0.0277777778f, 0.0277777778f, 0.0277777778f, 0.0277777778f
};

__kernel void init_zero(__global float* g, ulong total_floats) {
    ulong id = get_global_id(0);
    if (id < total_floats) g[id] = 0.0f;
}

__kernel void collide_stream(
    __global const float* g,
    __global float* g_next,
    __global const uchar* solid,
    int nx, int ny, int nz,
    float tau0, float Cs2
) {
    ulong idx = get_global_id(0);
    ulong N = (ulong)nx * (ulong)ny * (ulong)nz;
    if (idx >= N) return;
    if (solid[idx]) return;

    int z = (int)(idx % (ulong)nz);
    ulong xy = idx / (ulong)nz;
    int y = (int)(xy % (ulong)ny);
    int x = (int)(xy / (ulong)ny);

    float gi[19];
    float drho = 0.0f, jx = 0.0f, jy = 0.0f, jz = 0.0f;
    for (int i = 0; i < 19; ++i) {
        float v = g[(ulong)i * N + idx];
        gi[i] = v;
        drho += v;
        jx += v * (float)cx[i];
        jy += v * (float)cy[i];
        jz += v * (float)cz[i];
    }
    float rho = 1.0f + drho;
    float inv_rho = 1.0f / rho;
    float ux = jx * inv_rho;
    float uy = jy * inv_rho;
    float uz = jz * inv_rho;
    float u2 = ux*ux + uy*uy + uz*uz;

    float geq[19];
    float pxx = 0.0f, pyy = 0.0f, pzz = 0.0f, pxy = 0.0f, pxz = 0.0f, pyz = 0.0f;
    for (int i = 0; i < 19; ++i) {
        float cu = (float)cx[i]*ux + (float)cy[i]*uy + (float)cz[i]*uz;
        float eq = w[i] * (drho + rho * (3.0f*cu + 4.5f*cu*cu - 1.5f*u2));
        geq[i] = eq;
        float fneq = gi[i] - eq;
        pxx += (float)(cx[i]*cx[i]) * fneq;
        pyy += (float)(cy[i]*cy[i]) * fneq;
        pzz += (float)(cz[i]*cz[i]) * fneq;
        pxy += (float)(cx[i]*cy[i]) * fneq;
        pxz += (float)(cx[i]*cz[i]) * fneq;
        pyz += (float)(cy[i]*cz[i]) * fneq;
    }

    float pi_norm = sqrt(pxx*pxx + pyy*pyy + pzz*pzz + 2.0f*(pxy*pxy + pxz*pxz + pyz*pyz));
    float tau_loc = tau0;
    if (z >= nz - 14 && z < nz) {
        float s = (float)(z - (nz - 14)) / 14.0f;
        tau_loc += 0.15f * s * s;
    }
    float tau_eff = 0.5f * (tau_loc + sqrt(tau_loc*tau_loc + 18.0f * Cs2 * pi_norm * inv_rho));
    float one_m_w = 1.0f - (1.0f / tau_eff);

    {
        float gneq0 = 4.5f * w[0] * (-0.3333333333f * (pxx + pyy + pzz));
        g_next[idx] = geq[0] + one_m_w * gneq0;
    }

    for (int i = 1; i < 19; ++i) {
        float cix = (float)cx[i], ciy = (float)cy[i], ciz = (float)cz[i];
        float q_p = (cix*cix - 0.3333333333f)*pxx
                  + (ciy*ciy - 0.3333333333f)*pyy
                  + (ciz*ciz - 0.3333333333f)*pzz
                  + 2.0f*(cix*ciy*pxy + cix*ciz*pxz + ciy*ciz*pyz);
        float gneq = 4.5f * w[i] * q_p;
        float gstar = geq[i] + one_m_w * gneq;

        int nx2 = x + cx[i];
        if (nx2 < 0) nx2 += nx; else if (nx2 >= nx) nx2 -= nx;
        int ny2 = y + cy[i];
        if (ny2 < 0) ny2 += ny; else if (ny2 >= ny) ny2 -= ny;
        int nz2 = z + cz[i];
        if (nz2 >= 0 && nz2 < nz) {
            ulong dst = ((ulong)nx2 * (ulong)ny + (ulong)ny2) * (ulong)nz + (ulong)nz2;
            if (solid[dst]) {
                g_next[(ulong)opp[i] * N + idx] = gstar;
            } else {
                g_next[(ulong)i * N + dst] = gstar;
            }
        }
    }
}

__kernel void apply_bc(
    __global float* g,
    __global const uchar* solid,
    int nx, int ny, int nz,
    float ux_in, float uz_in, float uz_target
) {
    int x = get_global_id(0);
    int y = get_global_id(1);
    if (x >= nx || y >= ny) return;
    ulong N = (ulong)nx * (ulong)ny * (ulong)nz;

    // Inlet z = 0
    {
        ulong idx = ((ulong)x * (ulong)ny + (ulong)y) * (ulong)nz;
        if (!solid[idx]) {
            float gi[19];
            for (int i = 0; i < 19; ++i) gi[i] = g[(ulong)i * N + idx];

            float sum0 = (w[0]+gi[0]) + (w[1]+gi[1]) + (w[2]+gi[2]) + (w[3]+gi[3]) + (w[4]+gi[4])
                       + (w[7]+gi[7]) + (w[8]+gi[8]) + (w[9]+gi[9]) + (w[10]+gi[10]);
            float sum_neg = (w[6]+gi[6]) + (w[13]+gi[13]) + (w[14]+gi[14]) + (w[17]+gi[17]) + (w[18]+gi[18]);
            float rho_in = (sum0 + 2.0f * sum_neg) / (1.0f - uz_in);
            float drho_in = rho_in - 1.0f;
            float u2 = ux_in*ux_in + uz_in*uz_in;

            int in_idx[5] = {5, 11, 12, 15, 16};
            for (int k = 0; k < 5; ++k) {
                int i = in_idx[k];
                int oi = opp[i];
                float cu_i  = (float)cx[i]*ux_in + (float)cz[i]*uz_in;
                float cu_oi = (float)cx[oi]*ux_in + (float)cz[oi]*uz_in;
                float eq_i  = w[i]  * (drho_in + rho_in * (3.0f*cu_i  + 4.5f*cu_i*cu_i   - 1.5f*u2));
                float eq_oi = w[oi] * (drho_in + rho_in * (3.0f*cu_oi + 4.5f*cu_oi*cu_oi - 1.5f*u2));
                gi[i] = eq_i + (gi[oi] - eq_oi);
            }

            float pxx=0, pyy=0, pzz=0, pxy=0, pxz=0, pyz=0;
            float geq[19];
            for (int i = 0; i < 19; ++i) {
                float cu = (float)cx[i]*ux_in + (float)cz[i]*uz_in;
                geq[i] = w[i] * (drho_in + rho_in * (3.0f*cu + 4.5f*cu*cu - 1.5f*u2));
                float fneq = gi[i] - geq[i];
                pxx += (float)(cx[i]*cx[i])*fneq; pyy += (float)(cy[i]*cy[i])*fneq; pzz += (float)(cz[i]*cz[i])*fneq;
                pxy += (float)(cx[i]*cy[i])*fneq; pxz += (float)(cx[i]*cz[i])*fneq; pyz += (float)(cy[i]*cz[i])*fneq;
            }
            for (int i = 0; i < 19; ++i) {
                float cix = (float)cx[i], ciy = (float)cy[i], ciz = (float)cz[i];
                float q_p = (cix*cix - 0.3333333333f)*pxx + (ciy*ciy - 0.3333333333f)*pyy + (ciz*ciz - 0.3333333333f)*pzz
                          + 2.0f*(cix*ciy*pxy + cix*ciz*pxz + ciy*ciz*pyz);
                g[(ulong)i * N + idx] = geq[i] + 4.5f * w[i] * q_p;
            }
        }
    }

    // Outlet z = nz - 1
    {
        ulong idx_p = ((ulong)x * (ulong)ny + (ulong)y) * (ulong)nz + (ulong)(nz - 2);
        ulong idx   = ((ulong)x * (ulong)ny + (ulong)y) * (ulong)nz + (ulong)(nz - 1);
        if (!solid[idx]) {
            float gp[19];
            float dr_p = 0.0f, jx_p = 0.0f, jy_p = 0.0f, jz_p = 0.0f;
            for (int i = 0; i < 19; ++i) {
                float v = g[(ulong)i * N + idx_p];
                gp[i] = v;
                dr_p += v;
                jx_p += v * (float)cx[i];
                jy_p += v * (float)cy[i];
                jz_p += v * (float)cz[i];
            }
            float rho_p = 1.0f + dr_p;
            float inv_rp = 1.0f / rho_p;
            float ux = jx_p * inv_rp;
            float uy = jy_p * inv_rp;
            float uz = jz_p * inv_rp;
            float u2 = ux*ux + uy*uy + uz*uz;

            float dr_out = 1.7320508f * (uz - uz_target);
            float rho_out = 1.0f + dr_out;
            for (int i = 0; i < 19; ++i) {
                float cu = (float)cx[i]*ux + (float)cy[i]*uy + (float)cz[i]*uz;
                float eq_p = w[i] * (dr_p + rho_p * (3.0f*cu + 4.5f*cu*cu - 1.5f*u2));
                float eq_o = w[i] * (dr_out + rho_out * (3.0f*cu + 4.5f*cu*cu - 1.5f*u2));
                g[(ulong)i * N + idx] = eq_o + (gp[i] - eq_p);
            }
        }
    }
}

__kernel void measure_planes(
    __global const float* g,
    __global const uchar* solid,
    int nx, int ny, int nz,
    int z_in, int z_out,
    __global float* out_stats
) {
    int y = get_global_id(0);
    if (y >= ny) return;
    ulong N = (ulong)nx * (ulong)ny * (ulong)nz;
    float s_dr_in = 0, s_uz_in = 0, cnt_in = 0, s_dr_out = 0, s_uz_out = 0, cnt_out = 0;
    for (int x = 0; x < nx; ++x) {
        {
            ulong idx = ((ulong)x * (ulong)ny + (ulong)y) * (ulong)nz + (ulong)z_in;
            if (!solid[idx]) {
                float dr = 0, jz = 0;
                for (int i = 0; i < 19; ++i) {
                    float v = g[(ulong)i * N + idx];
                    dr += v;
                    jz += v * (float)cz[i];
                }
                s_dr_in += dr;
                s_uz_in += jz / (1.0f + dr);
                cnt_in += 1.0f;
            }
        }
        {
            ulong idx = ((ulong)x * (ulong)ny + (ulong)y) * (ulong)nz + (ulong)z_out;
            if (!solid[idx]) {
                float dr = 0, jz = 0;
                for (int i = 0; i < 19; ++i) {
                    float v = g[(ulong)i * N + idx];
                    dr += v;
                    jz += v * (float)cz[i];
                }
                s_dr_out += dr;
                s_uz_out += jz / (1.0f + dr);
                cnt_out += 1.0f;
            }
        }
    }
    out_stats[y * 6 + 0] = s_dr_in;
    out_stats[y * 6 + 1] = s_uz_in;
    out_stats[y * 6 + 2] = cnt_in;
    out_stats[y * 6 + 3] = s_dr_out;
    out_stats[y * 6 + 4] = s_uz_out;
    out_stats[y * 6 + 5] = cnt_out;
}

__kernel void extract_xz_slice(
    __global const float* g,
    __global const uchar* solid,
    int nx, int ny, int nz,
    int y_slice,
    float inv_ulat,
    __global float* out_xz
) {
    int x = get_global_id(0);
    int z = get_global_id(1);
    if (x >= nx || z >= nz) return;
    ulong N = (ulong)nx * (ulong)ny * (ulong)nz;
    ulong idx = ((ulong)x * (ulong)ny + (ulong)y_slice) * (ulong)nz + (ulong)z;
    if (solid[idx]) {
        out_xz[x * nz + z] = -1.0f;
        return;
    }
    float dr = 0.0f, jx = 0.0f, jy = 0.0f, jz = 0.0f;
    for (int i = 0; i < 19; ++i) {
        float v = g[(ulong)i * N + idx];
        dr += v;
        jx += v * (float)cx[i];
        jy += v * (float)cy[i];
        jz += v * (float)cz[i];
    }
    float inv_r = 1.0f / (1.0f + dr);
    float spd = sqrt(jx*jx + jy*jy + jz*jz) * inv_r * inv_ulat;
    out_xz[x * nz + z] = spd;
}
)CLC";

std::vector<uint8_t> buildPaddedDomain(const VoxelGrid& grid, const LbmRunConfig& cfg, int& pad_in, int& pad_out, int& nz) {
    double dx_m = grid.dx_mm * 1e-3;
    pad_in = std::max(16, static_cast<int>(std::round(4.0e-3 / dx_m)));
    pad_out = std::max(40, static_cast<int>(std::round(12.0e-3 / dx_m)));
    nz = pad_in + grid.nz + pad_out;

    size_t N = static_cast<size_t>(grid.nx) * grid.ny * nz;
    std::vector<uint8_t> solid(N, 0);

    for (int x = 0; x < grid.nx; ++x) {
        for (int y = 0; y < grid.ny; ++y) {
            uint8_t shroud_mask = cfg.full_bore_mode ? grid.at(x, y, 0) : 0;
            // In full_bore_mode, outer bore columns have solid all along Z
            bool col_outer_solid = false;
            if (cfg.full_bore_mode && shroud_mask) {
                bool all_s = true;
                for (int kz = 0; kz < grid.nz; ++kz) {
                    if (!grid.at(x, y, kz)) { all_s = false; break; }
                }
                col_outer_solid = all_s;
            }
            for (int z = 0; z < nz; ++z) {
                if (z >= pad_in && z < pad_in + grid.nz) {
                    int ks = z - pad_in;
                    int z_src = (cfg.flow_dir > 0) ? ks : (grid.nz - 1 - ks);
                    solid[(static_cast<size_t>(x) * grid.ny + y) * nz + z] = grid.at(x, y, z_src);
                } else if (col_outer_solid) {
                    solid[(static_cast<size_t>(x) * grid.ny + y) * nz + z] = 1;
                }
            }
        }
    }
    return solid;
}

LbmRunResult runOpenClLbm(
    const VoxelGrid& grid,
    const LbmRunConfig& cfg,
    const ComputeDevice& dev_info,
    std::atomic<bool>& cancel_flag,
    const std::function<void(const LbmStepUpdate&)>& on_progress,
    const std::function<void(const std::string&)>& on_log
) {
    LbmRunResult res;
    res.U_phys = cfg.U_phys;
    res.Vt_phys = cfg.Vt_phys;
    res.flow_dir = cfg.flow_dir;

    OclApi api;
    if (!api.load()) {
        res.error = "Библиотека libOpenCL.so.1 недоступна в системе";
        return res;
    }

    cl_uint np = 0;
    api.clGetPlatformIDs(0, nullptr, &np);
    if (np == 0 || dev_info.cl_platform_idx >= static_cast<int>(np)) {
        res.error = "Платформа OpenCL не найдена";
        return res;
    }
    std::vector<cl_platform_id> plats(np);
    api.clGetPlatformIDs(np, plats.data(), nullptr);
    cl_platform_id plat = plats[dev_info.cl_platform_idx];

    cl_uint nd = 0;
    api.clGetDeviceIDs(plat, CL_DEVICE_TYPE_ALL, 0, nullptr, &nd);
    if (nd == 0 || dev_info.cl_device_idx >= static_cast<int>(nd)) {
        res.error = "Устройство OpenCL не найдено";
        return res;
    }
    std::vector<cl_device_id> devs(nd);
    api.clGetDeviceIDs(plat, CL_DEVICE_TYPE_ALL, nd, devs.data(), nullptr);
    cl_device_id dev = devs[dev_info.cl_device_idx];

    cl_int err = 0;
    cl_context ctx = api.clCreateContext(nullptr, 1, &dev, nullptr, nullptr, &err);
    if (!ctx || err != 0) {
        res.error = "Ошибка clCreateContext (" + std::to_string(err) + ")";
        return res;
    }
    cl_command_queue q = api.clCreateCommandQueueWithProperties
        ? api.clCreateCommandQueueWithProperties(ctx, dev, nullptr, &err)
        : api.clCreateCommandQueue(ctx, dev, 0, &err);
    if (!q || err != 0) {
        api.clReleaseContext(ctx);
        res.error = "Ошибка clCreateCommandQueue (" + std::to_string(err) + ")";
        return res;
    }

    cl_program prog = api.clCreateProgramWithSource(ctx, 1, &OCL_KERNEL_SRC, nullptr, &err);
    err = api.clBuildProgram(prog, 1, &dev, "-cl-mad-enable", nullptr, nullptr);
    if (err != 0) {
        char log[16384] = {};
        api.clGetProgramBuildInfo(prog, dev, CL_PROGRAM_BUILD_LOG, sizeof(log), log, nullptr);
        res.error = std::string("Ошибка компиляции OpenCL-ядра: ") + log;
        api.clReleaseProgram(prog);
        api.clReleaseCommandQueue(q);
        api.clReleaseContext(ctx);
        return res;
    }

    cl_kernel k_init = api.clCreateKernel(prog, "init_zero", &err);
    cl_kernel k_step = api.clCreateKernel(prog, "collide_stream", &err);
    cl_kernel k_bc   = api.clCreateKernel(prog, "apply_bc", &err);
    cl_kernel k_meas = api.clCreateKernel(prog, "measure_planes", &err);
    cl_kernel k_xz   = api.clCreateKernel(prog, "extract_xz_slice", &err);

    int pad_in = 0, pad_out = 0, nz = 0;
    std::vector<uint8_t> solid = buildPaddedDomain(grid, cfg, pad_in, pad_out, nz);
    int nx = grid.nx, ny = grid.ny;
    size_t N = static_cast<size_t>(nx) * ny * nz;

    const double dx_m = grid.dx_mm * 1e-3;
    const double rho_phys = 1.184;
    const double nu_phys = 1.562e-5;
    double Re_cell = cfg.U_phys * dx_m / nu_phys;
    double nu_lat = cfg.u_lat / Re_cell;
    float tau0 = static_cast<float>(0.5 + 3.0 * nu_lat);
    double vt_lat = cfg.u_lat * (cfg.Vt_phys / cfg.U_phys);
    float Cs2 = static_cast<float>(cfg.smagorinsky_Cs * cfg.smagorinsky_Cs);

    if (on_log) {
        char msg[256];
        std::snprintf(msg, sizeof(msg),
            "[GPU] Сетка %dx%dx%d (%.2f млн узлов), dx=%.3f мм, U=%.2f м/с, напр.=%+d, tau0=%.5f",
            nx, ny, nz, N / 1e6, grid.dx_mm, cfg.U_phys, cfg.flow_dir, tau0);
        on_log(msg);
    }

    size_t g_bytes = N * 19 * sizeof(float);
    cl_mem d_g0 = api.clCreateBuffer(ctx, CL_MEM_READ_WRITE, g_bytes, nullptr, &err);
    cl_mem d_g1 = api.clCreateBuffer(ctx, CL_MEM_READ_WRITE, g_bytes, nullptr, &err);
    cl_mem d_solid = api.clCreateBuffer(ctx, CL_MEM_READ_ONLY | CL_MEM_COPY_HOST_PTR, N, solid.data(), &err);
    cl_mem d_stats = api.clCreateBuffer(ctx, CL_MEM_READ_WRITE, ny * 6 * sizeof(float), nullptr, &err);
    cl_mem d_xz = api.clCreateBuffer(ctx, CL_MEM_READ_WRITE, nx * nz * sizeof(float), nullptr, &err);

    if (!d_g0 || !d_g1 || !d_solid || !d_stats || !d_xz || err != 0) {
        if (d_g0) api.clReleaseMemObject(d_g0);
        if (d_g1) api.clReleaseMemObject(d_g1);
        if (d_solid) api.clReleaseMemObject(d_solid);
        if (d_stats) api.clReleaseMemObject(d_stats);
        if (d_xz) api.clReleaseMemObject(d_xz);
        api.clReleaseKernel(k_init); api.clReleaseKernel(k_step);
        api.clReleaseKernel(k_bc); api.clReleaseKernel(k_meas); api.clReleaseKernel(k_xz);
        api.clReleaseProgram(prog); api.clReleaseCommandQueue(q); api.clReleaseContext(ctx);
        res.error = "Не удалось выделить память GPU (недостаточно VRAM? Увеличьте шаг dx)";
        return res;
    }

    cl_ulong total_floats = static_cast<cl_ulong>(N) * 19ULL;
    size_t lsz1 = 256;
    size_t gsz_init = ((total_floats + lsz1 - 1) / lsz1) * lsz1;
    api.clSetKernelArg(k_init, 0, sizeof(cl_mem), &d_g0);
    api.clSetKernelArg(k_init, 1, sizeof(cl_ulong), &total_floats);
    api.clEnqueueNDRangeKernel(q, k_init, 1, nullptr, &gsz_init, &lsz1, 0, nullptr, nullptr);
    api.clSetKernelArg(k_init, 0, sizeof(cl_mem), &d_g1);
    api.clEnqueueNDRangeKernel(q, k_init, 1, nullptr, &gsz_init, &lsz1, 0, nullptr, nullptr);
    api.clFinish(q);

    size_t gsz_nodes = ((N + lsz1 - 1) / lsz1) * lsz1;
    size_t gsz_bc[2] = {static_cast<size_t>(nx), static_cast<size_t>(ny)};
    size_t gsz_meas = static_cast<size_t>(ny);
    size_t gsz_xz[2] = {static_cast<size_t>(nx), static_cast<size_t>(nz)};
    int z_in_m = 4;
    int z_out_m = nz - 12;
    int y_slice = ny / 2;
    float inv_ulat = static_cast<float>(1.0 / cfg.u_lat);

    api.clSetKernelArg(k_step, 2, sizeof(cl_mem), &d_solid);
    api.clSetKernelArg(k_step, 3, sizeof(int), &nx);
    api.clSetKernelArg(k_step, 4, sizeof(int), &ny);
    api.clSetKernelArg(k_step, 5, sizeof(int), &nz);
    api.clSetKernelArg(k_step, 6, sizeof(float), &tau0);
    api.clSetKernelArg(k_step, 7, sizeof(float), &Cs2);

    api.clSetKernelArg(k_bc, 1, sizeof(cl_mem), &d_solid);
    api.clSetKernelArg(k_bc, 2, sizeof(int), &nx);
    api.clSetKernelArg(k_bc, 3, sizeof(int), &ny);
    api.clSetKernelArg(k_bc, 4, sizeof(int), &nz);

    api.clSetKernelArg(k_meas, 1, sizeof(cl_mem), &d_solid);
    api.clSetKernelArg(k_meas, 2, sizeof(int), &nx);
    api.clSetKernelArg(k_meas, 3, sizeof(int), &ny);
    api.clSetKernelArg(k_meas, 4, sizeof(int), &nz);
    api.clSetKernelArg(k_meas, 5, sizeof(int), &z_in_m);
    api.clSetKernelArg(k_meas, 6, sizeof(int), &z_out_m);
    api.clSetKernelArg(k_meas, 7, sizeof(cl_mem), &d_stats);

    api.clSetKernelArg(k_xz, 1, sizeof(cl_mem), &d_solid);
    api.clSetKernelArg(k_xz, 2, sizeof(int), &nx);
    api.clSetKernelArg(k_xz, 3, sizeof(int), &ny);
    api.clSetKernelArg(k_xz, 4, sizeof(int), &nz);
    api.clSetKernelArg(k_xz, 5, sizeof(int), &y_slice);
    api.clSetKernelArg(k_xz, 6, sizeof(float), &inv_ulat);
    api.clSetKernelArg(k_xz, 7, sizeof(cl_mem), &d_xz);

    std::vector<float> h_stats(ny * 6);
    std::vector<float> h_xz(nx * nz);
    std::vector<double> dp_hist;
    const int avg_start = std::max(500, static_cast<int>(cfg.max_steps * 0.65));

    auto t0 = std::chrono::steady_clock::now();
    bool diverged = false;

    for (int step = 1; step <= cfg.max_steps; ++step) {
        if (cancel_flag.load()) {
            res.cancelled = true;
            break;
        }
        double ramp = std::min(1.0, static_cast<double>(step) / 600.0);
        float uz_in = static_cast<float>(cfg.u_lat * ramp);
        float ux_in = static_cast<float>(vt_lat * ramp);

        api.clSetKernelArg(k_step, 0, sizeof(cl_mem), &d_g0);
        api.clSetKernelArg(k_step, 1, sizeof(cl_mem), &d_g1);
        api.clEnqueueNDRangeKernel(q, k_step, 1, nullptr, &gsz_nodes, &lsz1, 0, nullptr, nullptr);

        api.clSetKernelArg(k_bc, 0, sizeof(cl_mem), &d_g1);
        api.clSetKernelArg(k_bc, 5, sizeof(float), &ux_in);
        api.clSetKernelArg(k_bc, 6, sizeof(float), &uz_in);
        api.clSetKernelArg(k_bc, 7, sizeof(float), &uz_in);
        api.clEnqueueNDRangeKernel(q, k_bc, 2, nullptr, gsz_bc, nullptr, 0, nullptr, nullptr);

        std::swap(d_g0, d_g1);
        if (step % 50 == 0) api.clFinish(q);

        if (step % 250 == 0 || step == cfg.max_steps) {
            api.clSetKernelArg(k_meas, 0, sizeof(cl_mem), &d_g0);
            api.clEnqueueNDRangeKernel(q, k_meas, 1, nullptr, &gsz_meas, nullptr, 0, nullptr, nullptr);
            api.clEnqueueReadBuffer(q, d_stats, CL_TRUE, 0, ny * 6 * sizeof(float), h_stats.data(), 0, nullptr, nullptr);

            api.clSetKernelArg(k_xz, 0, sizeof(cl_mem), &d_g0);
            api.clEnqueueNDRangeKernel(q, k_xz, 2, nullptr, gsz_xz, nullptr, 0, nullptr, nullptr);
            api.clEnqueueReadBuffer(q, d_xz, CL_TRUE, 0, nx * nz * sizeof(float), h_xz.data(), 0, nullptr, nullptr);

            double s_dr_in = 0, s_uz_in = 0, c_in = 0, s_dr_out = 0, s_uz_out = 0, c_out = 0;
            for (int y = 0; y < ny; ++y) {
                s_dr_in  += h_stats[y * 6 + 0];
                s_uz_in  += h_stats[y * 6 + 1];
                c_in     += h_stats[y * 6 + 2];
                s_dr_out += h_stats[y * 6 + 3];
                s_uz_out += h_stats[y * 6 + 4];
                c_out    += h_stats[y * 6 + 5];
            }
            double dr_in = s_dr_in / std::max(1.0, c_in);
            double dr_out = s_dr_out / std::max(1.0, c_out);
            double u_in = s_uz_in / std::max(1.0, c_in);
            double u_out = s_uz_out / std::max(1.0, c_out);
            double dp_lat = (dr_in - dr_out) / 3.0;
            double dp_phys = dp_lat * rho_phys * (cfg.U_phys / cfg.u_lat) * (cfg.U_phys / cfg.u_lat);

            if (!std::isfinite(dp_phys)) {
                diverged = true;
                res.error = "Расчёт разошёлся (NaN/Inf) на шаге " + std::to_string(step) + " — попробуйте уменьшить u_lat";
                break;
            }
            if (step >= avg_start) dp_hist.push_back(dp_phys);

            double dt_s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            double u_ratio = u_out / (u_in + 1e-12);

            double u_max_n = 1.0;
            for (float v : h_xz) {
                if (v > u_max_n && std::isfinite(v)) u_max_n = v;
            }

            if (on_progress) {
                LbmStepUpdate upd;
                upd.step = step;
                upd.max_steps = cfg.max_steps;
                upd.elapsed_sec = dt_s;
                upd.dp_pa = dp_phys;
                upd.dp_mmh2o = dp_phys / 9.80665;
                upd.u_ratio = u_ratio;
                upd.xz_slice.nx = nx;
                upd.xz_slice.nz = nz;
                upd.xz_slice.speed_norm = h_xz;
                upd.xz_slice.u_max_norm = u_max_n;
                on_progress(upd);
            }
            if (on_log && (step % 500 == 0 || step == cfg.max_steps)) {
                char msg[256];
                std::snprintf(msg, sizeof(msg),
                    "  шаг %5d (%.1f с): dP=%.2f Па (%.2f мм H2O), u_вых/u_вх=%.4f",
                    step, dt_s, dp_phys, dp_phys / 9.80665, u_ratio);
                on_log(msg);
            }
        }
    }

    res.elapsed_sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    if (!diverged && !res.cancelled && !dp_hist.empty()) {
        double sum = 0.0;
        for (double v : dp_hist) sum += v;
        res.dp_pa = sum / static_cast<double>(dp_hist.size());
        res.dp_mmh2o = res.dp_pa / 9.80665;
        res.K_loss = res.dp_pa / (0.5 * rho_phys * cfg.U_phys * cfg.U_phys);
        res.ok = true;
        res.final_xz_slice.nx = nx;
        res.final_xz_slice.nz = nz;
        res.final_xz_slice.speed_norm = std::move(h_xz);
        double u_max_n = 1.0;
        for (float v : res.final_xz_slice.speed_norm) if (v > u_max_n) u_max_n = v;
        res.final_xz_slice.u_max_norm = u_max_n;
    }

    api.clReleaseMemObject(d_g0);
    api.clReleaseMemObject(d_g1);
    api.clReleaseMemObject(d_solid);
    api.clReleaseMemObject(d_stats);
    api.clReleaseMemObject(d_xz);
    api.clReleaseKernel(k_init);
    api.clReleaseKernel(k_step);
    api.clReleaseKernel(k_bc);
    api.clReleaseKernel(k_meas);
    api.clReleaseKernel(k_xz);
    api.clReleaseProgram(prog);
    api.clReleaseCommandQueue(q);
    api.clReleaseContext(ctx);
    return res;
}

LbmRunResult runCpuOpenMpLbm(
    const VoxelGrid& grid,
    const LbmRunConfig& cfg,
    std::atomic<bool>& cancel_flag,
    const std::function<void(const LbmStepUpdate&)>& on_progress,
    const std::function<void(const std::string&)>& on_log
) {
    LbmRunResult res;
    res.U_phys = cfg.U_phys;
    res.Vt_phys = cfg.Vt_phys;
    res.flow_dir = cfg.flow_dir;

    int pad_in = 0, pad_out = 0, nz = 0;
    std::vector<uint8_t> solid = buildPaddedDomain(grid, cfg, pad_in, pad_out, nz);
    int nx = grid.nx, ny = grid.ny;
    size_t N = static_cast<size_t>(nx) * ny * nz;

    const double dx_m = grid.dx_mm * 1e-3;
    const double rho_phys = 1.184;
    const double nu_phys = 1.562e-5;
    double Re_cell = cfg.U_phys * dx_m / nu_phys;
    double nu_lat = cfg.u_lat / Re_cell;
    float tau0 = static_cast<float>(0.5 + 3.0 * nu_lat);
    double vt_lat = cfg.u_lat * (cfg.Vt_phys / cfg.U_phys);
    float Cs2 = static_cast<float>(cfg.smagorinsky_Cs * cfg.smagorinsky_Cs);

    if (on_log) {
        char msg[256];
        std::snprintf(msg, sizeof(msg),
            "[CPU OpenMP %d потоков] Сетка %dx%dx%d (%.2f млн узлов), dx=%.3f мм, U=%.2f м/с, напр.=%+d, tau0=%.5f",
            omp_get_max_threads(), nx, ny, nz, N / 1e6, grid.dx_mm, cfg.U_phys, cfg.flow_dir, tau0);
        on_log(msg);
    }

    std::vector<float> g0(N * 19, 0.0f);
    std::vector<float> g1(N * 19, 0.0f);
    std::vector<float> h_xz(nx * nz, 0.0f);

    std::vector<double> dp_hist;
    const int avg_start = std::max(500, static_cast<int>(cfg.max_steps * 0.65));
    int z_in_m = 4;
    int z_out_m = nz - 12;
    int y_slice = ny / 2;
    float inv_ulat = static_cast<float>(1.0 / cfg.u_lat);

    auto t0 = std::chrono::steady_clock::now();
    bool diverged = false;

    for (int step = 1; step <= cfg.max_steps; ++step) {
        if (cancel_flag.load()) {
            res.cancelled = true;
            break;
        }
        double ramp = std::min(1.0, static_cast<double>(step) / 600.0);
        float uz_in = static_cast<float>(cfg.u_lat * ramp);
        float ux_in = static_cast<float>(vt_lat * ramp);

        #pragma omp parallel for collapse(2) schedule(static)
        for (int x = 0; x < nx; ++x) {
            for (int y = 0; y < ny; ++y) {
                for (int z = 0; z < nz; ++z) {
                    size_t idx = (static_cast<size_t>(x) * ny + y) * nz + z;
                    if (solid[idx]) continue;

                    float gi[19];
                    float drho = 0.0f, jx = 0.0f, jy = 0.0f, jz = 0.0f;
                    for (int i = 0; i < 19; ++i) {
                        float v = g0[static_cast<size_t>(i) * N + idx];
                        gi[i] = v;
                        drho += v;
                        jx += v * cx[i];
                        jy += v * cy[i];
                        jz += v * cz[i];
                    }
                    float rho = 1.0f + drho;
                    float inv_rho = 1.0f / rho;
                    float ux = jx * inv_rho, uy = jy * inv_rho, uz = jz * inv_rho;
                    float u2 = ux*ux + uy*uy + uz*uz;

                    float geq[19];
                    float pxx=0, pyy=0, pzz=0, pxy=0, pxz=0, pyz=0;
                    for (int i = 0; i < 19; ++i) {
                        float cu = cx[i]*ux + cy[i]*uy + cz[i]*uz;
                        float eq = static_cast<float>(w19[i]) * (drho + rho * (3.0f*cu + 4.5f*cu*cu - 1.5f*u2));
                        geq[i] = eq;
                        float fneq = gi[i] - eq;
                        pxx += (cx[i]*cx[i]) * fneq; pyy += (cy[i]*cy[i]) * fneq; pzz += (cz[i]*cz[i]) * fneq;
                        pxy += (cx[i]*cy[i]) * fneq; pxz += (cx[i]*cz[i]) * fneq; pyz += (cy[i]*cz[i]) * fneq;
                    }
                    float pi_norm = std::sqrt(pxx*pxx + pyy*pyy + pzz*pzz + 2.0f*(pxy*pxy + pxz*pxz + pyz*pyz));
                    float tau_loc = tau0;
                    if (z >= nz - 8) {
                        float s = static_cast<float>(z - (nz - 8)) / 8.0f;
                        tau_loc += 0.25f * s * s;
                    }
                    float tau_eff = 0.5f * (tau_loc + std::sqrt(tau_loc*tau_loc + 18.0f * Cs2 * pi_norm * inv_rho));
                    float one_m_w = 1.0f - (1.0f / tau_eff);

                    g1[idx] = geq[0] + one_m_w * (4.5f * static_cast<float>(w19[0]) * (-0.3333333333f * (pxx + pyy + pzz)));
                    for (int i = 1; i < 19; ++i) {
                        float cix = cx[i], ciy = cy[i], ciz = cz[i];
                        float q_p = (cix*cix - 0.3333333333f)*pxx + (ciy*ciy - 0.3333333333f)*pyy + (ciz*ciz - 0.3333333333f)*pzz
                                  + 2.0f*(cix*ciy*pxy + cix*ciz*pxz + ciy*ciz*pyz);
                        float gstar = geq[i] + one_m_w * (4.5f * static_cast<float>(w19[i]) * q_p);
                        int nx2 = (x + cx[i] + nx) % nx;
                        int ny2 = (y + cy[i] + ny) % ny;
                        int nz2 = z + cz[i];
                        if (nz2 >= 0 && nz2 < nz) {
                            size_t dst = (static_cast<size_t>(nx2) * ny + ny2) * nz + nz2;
                            if (solid[dst]) g1[static_cast<size_t>(opp[i]) * N + idx] = gstar;
                            else            g1[static_cast<size_t>(i) * N + dst] = gstar;
                        }
                    }
                }
            }
        }

        // BCs
        #pragma omp parallel for collapse(2) schedule(static)
        for (int x = 0; x < nx; ++x) {
            for (int y = 0; y < ny; ++y) {
                // Inlet z=0
                size_t idx0 = (static_cast<size_t>(x) * ny + y) * nz;
                if (!solid[idx0]) {
                    float gi[19];
                    for (int i = 0; i < 19; ++i) gi[i] = g1[static_cast<size_t>(i) * N + idx0];
                    auto fv = [&](int i) { return static_cast<float>(w19[i]) + gi[i]; };
                    float sum0 = fv(0)+fv(1)+fv(2)+fv(3)+fv(4)+fv(7)+fv(8)+fv(9)+fv(10);
                    float sum_neg = fv(6)+fv(13)+fv(14)+fv(17)+fv(18);
                    float rho_in = (sum0 + 2.0f * sum_neg) / (1.0f - uz_in);
                    float drho_in = rho_in - 1.0f;
                    float u2 = ux_in*ux_in + uz_in*uz_in;
                    int in_idx[5] = {5, 11, 12, 15, 16};
                    for (int k = 0; k < 5; ++k) {
                        int i = in_idx[k], oi = opp[i];
                        float cui = cx[i]*ux_in + cz[i]*uz_in;
                        float cuo = cx[oi]*ux_in + cz[oi]*uz_in;
                        float eqi = static_cast<float>(w19[i])  * (drho_in + rho_in*(3.0f*cui + 4.5f*cui*cui - 1.5f*u2));
                        float eqo = static_cast<float>(w19[oi]) * (drho_in + rho_in*(3.0f*cuo + 4.5f*cuo*cuo - 1.5f*u2));
                        gi[i] = eqi + (gi[oi] - eqo);
                    }
                    float pxx=0, pyy=0, pzz=0, pxy=0, pxz=0, pyz=0, geq[19];
                    for (int i = 0; i < 19; ++i) {
                        float cu = cx[i]*ux_in + cz[i]*uz_in;
                        geq[i] = static_cast<float>(w19[i]) * (drho_in + rho_in*(3.0f*cu + 4.5f*cu*cu - 1.5f*u2));
                        float fneq = gi[i] - geq[i];
                        pxx += (cx[i]*cx[i])*fneq; pyy += (cy[i]*cy[i])*fneq; pzz += (cz[i]*cz[i])*fneq;
                        pxy += (cx[i]*cy[i])*fneq; pxz += (cx[i]*cz[i])*fneq; pyz += (cy[i]*cz[i])*fneq;
                    }
                    for (int i = 0; i < 19; ++i) {
                        float cix=cx[i], ciy=cy[i], ciz=cz[i];
                        float qp = (cix*cix-0.3333333333f)*pxx + (ciy*ciy-0.3333333333f)*pyy + (ciz*ciz-0.3333333333f)*pzz
                                 + 2.0f*(cix*ciy*pxy + cix*ciz*pxz + ciy*ciz*pyz);
                        g1[static_cast<size_t>(i)*N + idx0] = geq[i] + 4.5f*static_cast<float>(w19[i])*qp;
                    }
                }
                // Outlet z=nz-1
                size_t idx_p = (static_cast<size_t>(x) * ny + y) * nz + (nz - 2);
                size_t idx_o = (static_cast<size_t>(x) * ny + y) * nz + (nz - 1);
                if (!solid[idx_o]) {
                    float gp[19], dr_p=0, jx_p=0, jy_p=0, jz_p=0;
                    for (int i = 0; i < 19; ++i) {
                        float v = g1[static_cast<size_t>(i)*N + idx_p];
                        gp[i] = v; dr_p += v; jx_p += v*cx[i]; jy_p += v*cy[i]; jz_p += v*cz[i];
                    }
                    float rho_p = 1.0f + dr_p, inv_rp = 1.0f / rho_p;
                    float ux = jx_p*inv_rp, uy = jy_p*inv_rp, uz = jz_p*inv_rp;
                    float u2 = ux*ux + uy*uy + uz*uz;
                    float dr_out = 1.7320508f * (uz - uz_in), rho_out = 1.0f + dr_out;
                    for (int i = 0; i < 19; ++i) {
                        float cu = cx[i]*ux + cy[i]*uy + cz[i]*uz;
                        float eq_p = static_cast<float>(w19[i]) * (dr_p + rho_p*(3.0f*cu + 4.5f*cu*cu - 1.5f*u2));
                        float eq_o = static_cast<float>(w19[i]) * (dr_out + rho_out*(3.0f*cu + 4.5f*cu*cu - 1.5f*u2));
                        g1[static_cast<size_t>(i)*N + idx_o] = eq_o + (gp[i] - eq_p);
                    }
                }
            }
        }

        std::swap(g0, g1);

        if (step % 250 == 0 || step == cfg.max_steps) {
            double s_dr_in=0, s_uz_in=0, c_in=0, s_dr_out=0, s_uz_out=0, c_out=0;
            #pragma omp parallel for reduction(+:s_dr_in,s_uz_in,c_in,s_dr_out,s_uz_out,c_out) collapse(2)
            for (int x = 0; x < nx; ++x) {
                for (int y = 0; y < ny; ++y) {
                    size_t idx_i = (static_cast<size_t>(x) * ny + y) * nz + z_in_m;
                    if (!solid[idx_i]) {
                        float dr=0, jz=0;
                        for (int i = 0; i < 19; ++i) { float v = g0[static_cast<size_t>(i)*N + idx_i]; dr+=v; jz+=v*cz[i]; }
                        s_dr_in += dr; s_uz_in += jz/(1.0f+dr); c_in += 1.0;
                    }
                    size_t idx_o = (static_cast<size_t>(x) * ny + y) * nz + z_out_m;
                    if (!solid[idx_o]) {
                        float dr=0, jz=0;
                        for (int i = 0; i < 19; ++i) { float v = g0[static_cast<size_t>(i)*N + idx_o]; dr+=v; jz+=v*cz[i]; }
                        s_dr_out += dr; s_uz_out += jz/(1.0f+dr); c_out += 1.0;
                    }
                }
            }
            double dr_in = s_dr_in / std::max(1.0, c_in);
            double dr_out = s_dr_out / std::max(1.0, c_out);
            double u_in = s_uz_in / std::max(1.0, c_in);
            double u_out = s_uz_out / std::max(1.0, c_out);
            double dp_lat = (dr_in - dr_out) / 3.0;
            double dp_phys = dp_lat * rho_phys * (cfg.U_phys / cfg.u_lat) * (cfg.U_phys / cfg.u_lat);
            if (!std::isfinite(dp_phys)) {
                diverged = true;
                res.error = "Расчёт разошёлся (NaN/Inf) на шаге " + std::to_string(step) + " — попробуйте уменьшить u_lat";
                break;
            }
            if (step >= avg_start) dp_hist.push_back(dp_phys);

            double u_max_n = 1.0;
            for (int x = 0; x < nx; ++x) {
                for (int z = 0; z < nz; ++z) {
                    size_t idx = (static_cast<size_t>(x) * ny + y_slice) * nz + z;
                    if (solid[idx]) { h_xz[x * nz + z] = -1.0f; continue; }
                    float dr=0, jx=0, jy=0, jz=0;
                    for (int i = 0; i < 19; ++i) {
                        float v = g0[static_cast<size_t>(i)*N + idx];
                        dr += v; jx += v*cx[i]; jy += v*cy[i]; jz += v*cz[i];
                    }
                    float spd = std::sqrt(jx*jx+jy*jy+jz*jz) / (1.0f+dr) * inv_ulat;
                    h_xz[x * nz + z] = spd;
                    if (spd > u_max_n) u_max_n = spd;
                }
            }

            double dt_s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            double u_ratio = u_out / (u_in + 1e-12);
            if (on_progress) {
                LbmStepUpdate upd;
                upd.step = step;
                upd.max_steps = cfg.max_steps;
                upd.elapsed_sec = dt_s;
                upd.dp_pa = dp_phys;
                upd.dp_mmh2o = dp_phys / 9.80665;
                upd.u_ratio = u_ratio;
                upd.xz_slice.nx = nx;
                upd.xz_slice.nz = nz;
                upd.xz_slice.speed_norm = h_xz;
                upd.xz_slice.u_max_norm = u_max_n;
                on_progress(upd);
            }
            if (on_log && (step % 500 == 0 || step == cfg.max_steps)) {
                char msg[256];
                std::snprintf(msg, sizeof(msg),
                    "  шаг %5d (%.1f с): dP=%.2f Па (%.2f мм H2O), u_вых/u_вх=%.4f",
                    step, dt_s, dp_phys, dp_phys / 9.80665, u_ratio);
                on_log(msg);
            }
        }
    }

    res.elapsed_sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    if (!diverged && !res.cancelled && !dp_hist.empty()) {
        double sum = 0.0;
        for (double v : dp_hist) sum += v;
        res.dp_pa = sum / static_cast<double>(dp_hist.size());
        res.dp_mmh2o = res.dp_pa / 9.80665;
        res.K_loss = res.dp_pa / (0.5 * rho_phys * cfg.U_phys * cfg.U_phys);
        res.ok = true;
        res.final_xz_slice.nx = nx;
        res.final_xz_slice.nz = nz;
        res.final_xz_slice.speed_norm = std::move(h_xz);
        double u_max_n = 1.0;
        for (float v : res.final_xz_slice.speed_norm) if (v > u_max_n) u_max_n = v;
        res.final_xz_slice.u_max_norm = u_max_n;
    }
    return res;
}

} // namespace

std::vector<ComputeDevice> enumerateComputeDevices() {
    std::vector<ComputeDevice> list;
    OclApi api;
    if (api.load()) {
        cl_uint np = 0;
        if (api.clGetPlatformIDs(0, nullptr, &np) == 0 && np > 0) {
            std::vector<cl_platform_id> plats(np);
            api.clGetPlatformIDs(np, plats.data(), nullptr);
            for (cl_uint p = 0; p < np; ++p) {
                char pname[128] = {};
                if (api.clGetPlatformInfo) {
                    api.clGetPlatformInfo(plats[p], CL_PLATFORM_NAME, sizeof(pname), pname, nullptr);
                }
                cl_uint nd = 0;
                if (api.clGetDeviceIDs(plats[p], CL_DEVICE_TYPE_ALL, 0, nullptr, &nd) == 0 && nd > 0) {
                    std::vector<cl_device_id> devs(nd);
                    api.clGetDeviceIDs(plats[p], CL_DEVICE_TYPE_ALL, nd, devs.data(), nullptr);
                    for (cl_uint d = 0; d < nd; ++d) {
                        char dname[256] = {};
                        cl_bitfield dtype = 0;
                        cl_uint cu = 0;
                        cl_ulong vram = 0;
                        api.clGetDeviceInfo(devs[d], CL_DEVICE_NAME, sizeof(dname), dname, nullptr);
                        api.clGetDeviceInfo(devs[d], CL_DEVICE_TYPE, sizeof(dtype), &dtype, nullptr);
                        api.clGetDeviceInfo(devs[d], CL_DEVICE_MAX_COMPUTE_UNITS, sizeof(cu), &cu, nullptr);
                        api.clGetDeviceInfo(devs[d], CL_DEVICE_GLOBAL_MEM_SIZE, sizeof(vram), &vram, nullptr);

                        ComputeDevice cd;
                        cd.is_opencl = true;
                        cd.cl_platform_idx = static_cast<int>(p);
                        cd.cl_device_idx = static_cast<int>(d);
                        cd.name = std::string("[GPU OpenCL] ") + dname;
                        cd.details = std::string(pname) + ", " + std::to_string(cu) + " блоков CU, " +
                                     std::to_string(vram / (1024ULL * 1024ULL)) + " МБ VRAM";
                        list.push_back(std::move(cd));
                    }
                }
            }
        }
    }
    ComputeDevice cpu;
    cpu.is_opencl = false;
    cpu.name = "[CPU OpenMP] Многопоточный (" + std::to_string(omp_get_max_threads()) + " потоков)";
    cpu.details = "Резервный CPU-решатель D3Q19";
    list.push_back(std::move(cpu));
    return list;
}

LbmRunResult runLbmSimulation(
    const VoxelGrid& grid,
    const LbmRunConfig& cfg,
    const ComputeDevice& dev,
    std::atomic<bool>& cancel_flag,
    const std::function<void(const LbmStepUpdate&)>& on_progress,
    const std::function<void(const std::string&)>& on_log
) {
    if (dev.is_opencl) {
        return runOpenClLbm(grid, cfg, dev, cancel_flag, on_progress, on_log);
    }
    return runCpuOpenMpLbm(grid, cfg, cancel_flag, on_progress, on_log);
}
