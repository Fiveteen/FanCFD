#pragma once

#include <string>
#include <vector>

enum class FanCurveShape {
    TypicalSP = 0,  // P = Pmax * (1 - 0.65*q - 0.35*q^2)
    Linear    = 1,  // P = Pmax * (1 - q)
    Convex    = 2   // P = Pmax * (1 - q^1.6)
};

enum class FanMountMode {
    FlushAnnulus = 0,  // Fan mounted flush: effective area = pi*(R_bore^2 - R_hub^2)
    SpacedFullBore = 1 // 5-10 mm spacer: full bore circle pi*R_bore^2
};

struct FanSpec {
    std::string name = "ID-Cooling AT-120-K (120mm 3000 RPM)";
    double max_cfm = 83.0;
    double max_mmh2o = 5.04;
    double rpm = 3000.0;
    double bore_diam_mm = 114.0;
    double hub_diam_mm = 42.0;
    FanCurveShape curve_shape = FanCurveShape::TypicalSP;
    FanMountMode mount_mode = FanMountMode::FlushAnnulus;

    double maxFlowM3s() const { return max_cfm * 0.0283168466 / 60.0; }
    double maxPressurePa() const { return max_mmh2o * 9.80665; }
    double effectiveAreaM2() const;
    double evalPressurePa(double q_frac) const; // q_frac in [0, 1]
};

std::vector<FanSpec> defaultFanPresets();

struct CfdPoint {
    double U_phys = 0.0;
    double dp_pa = 0.0;
    double K_loss = 0.0;
};

struct OperatingPoint {
    bool valid = false;
    double darcy_a = 0.0;       // dP = a*U + b*U^2 [Pa]
    double forchheimer_b = 0.0;
    double q_cfm = 0.0;
    double q_m3h = 0.0;
    double flow_loss_pct = 0.0;
    double dp_pa = 0.0;
    double dp_mmh2o = 0.0;
    double u_face_ms = 0.0;
    double k_at_op = 0.0;

    // Reference standard wire/honeycomb grille (K=1.0)
    double ref_q_cfm = 0.0;
    double ref_loss_pct = 0.0;
};

void fitDarcyForchheimer(const std::vector<CfdPoint>& pts, double& a_out, double& b_out);
OperatingPoint solveOperatingPoint(const FanSpec& fan, double darcy_a, double forchheimer_b);
