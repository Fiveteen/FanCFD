# FanGrilleCFD

A native **Qt6 + OpenCL GPU / OpenMP CPU** 3D Lattice Boltzmann Method (D3Q19 Regularized + Smagorinsky LES) aerodynamic analyzer for 3D-printed PC fan grilles (`.stl`).

Load any `.stl` grille mesh, inspect its internal geometry, run a 3D CFD airflow sweep on your GPU (AMD/NVIDIA/Intel via OpenCL, with automatic multi-threaded CPU OpenMP fallback), and automatically intersect the grille's Darcy–Forchheimer pressure-drop curve with your fan's **P–Q curve** to predict real-world **CFM loss** and operating static pressure.

## Features

- **Fast Native STL Loader & Voxelizer**: Supports both Binary and ASCII `.stl` files with OpenMP-accelerated 2D-binned Z-ray parity voxelization.
- **Geometric Diagnostics**: Computes 3D void porosity, straight-line-of-sight open area along Z, minimum Z-slice open area, wetted surface area, and hydraulic diameter ($D_h$).
- **Two Domain Modes**:
  - **Periodic Unit Cell**: High-resolution ($0.10\text{–}0.20\text{ mm}$) periodic lattice simulation for repeating grilles (gyroid, honeycomb, chevron, louver meshes).
  - **Full Circular Fan Bore**: Non-periodic full-aperture simulation with shroud/hub masking for radial or asymmetric grilles.
- **GPU-Accelerated 3D CFD Solver**:
  - D3Q19 Regularized LBM + Smagorinsky Subgrid-Scale LES + Half-way Bounce-Back + Non-reflecting sponge/extrapolated outlet.
  - Dynamically loads `libOpenCL.so.1` via `dlopen` (works on Mesa RusticL, ROCm, NVIDIA, Intel without compile-time OpenCL SDK headers).
  - Built-in **CPU OpenMP fallback** if no OpenCL GPU is selected.
- **Fan P–Q Curve Intersection**:
  - Presets for **ID-Cooling AT-120-K (3000 RPM, 83 CFM, 5.04 mmH₂O)**, Phanteks T30, Arctic P12 Max, Noctua NF-A12x25, and custom fan specs.
  - Real-time Darcy–Forchheimer fitting ($\Delta P(U) = a U + b U^2$) and comparison against a standard $K = 1.0$ wire/honeycomb grille.
- **Live Visualization & Export**:
  - Interactive XY cross-section slider and live XZ CFD velocity field ($|u|/U_{\text{in}}$) heatmap.
  - Interactive P–Q curve chart with PNG export and Markdown report generation.

## Build Requirements (Arch Linux / CachyOS / Ubuntu / Fedora)

- C++20 compiler (`gcc` / `clang`)
- `cmake >= 3.20`, `ninja` or `make`
- `qt6-base` (`Core`, `Gui`, `Widgets`, `Concurrent`)
- OpenMP
- Optional runtime GPU acceleration: OpenCL ICD (`opencl-mesa` / `rocm-opencl-runtime` / `nvidia-utils` / `intel-compute-runtime`)

## Build & Run

```bash
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j

# Launch GUI (optionally pass an .stl file)
./build/fan-grille-cfd /path/to/grille.stl

# Headless CLI smoke test
./build/fan-grille-cfd --smoke-test /path/to/grille.stl
```

## License

MIT
