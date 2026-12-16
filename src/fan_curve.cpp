#include "fan_curve.hpp"

#include <algorithm>
#include <cmath>

namespace {
constexpr double PI = 3.14159265358979323846;
}

double FanSpec::effectiveAreaM2() const {
    double r_b = 0.5 * bore_diam_mm * 1e-3;
    double r_h = 0.5 * hub_diam_mm * 1e-3;
    if (mount_mode == FanMountMode::FlushAnnulus && r_b > r_h) {
        return PI * (r_b * r_b - r_h * r_h);
    }
    return PI * r_b * r_b;
}

double FanSpec::evalPressurePa(double q_frac) const {
    double q = std::clamp(q_frac, 0.0, 1.0);
    double pmax = maxPressurePa();
    switch (curve_shape) {
        case FanCurveShape::Linear:
            return pmax * (1.0 - q);
        case FanCurveShape::Convex:
            return pmax * (1.0 - std::pow(q, 1.6));
        case FanCurveShape::TypicalSP:
        default:
            return pmax * (1.0 - 0.65 * q - 0.35 * q * q);
    }
}

std::vector<FanSpec> defaultFanPresets() {
    return {
        {"ID-Cooling AT-120-K (120mm, 3000 RPM)", 83.0, 5.04, 3000.0, 114.0, 42.0, FanCurveShape::TypicalSP, FanMountMode::FlushAnnulus},
        {"Phanteks T30-120 Advanced (3000 RPM)", 101.0, 7.11, 3000.0, 114.0, 44.0, FanCurveShape::TypicalSP, FanMountMode::FlushAnnulus},
        {"Arctic P12 Max (120mm, 3300 RPM)", 81.04, 4.35, 3300.0, 114.0, 42.0, FanCurveShape::TypicalSP, FanMountMode::FlushAnnulus},
        {"Noctua NF-A12x25 PWM (120mm, 2000 RPM)", 60.09, 2.34, 2000.0, 114.0, 42.0, FanCurveShape::Convex, FanMountMode::FlushAnnulus},
        {"Typical 120mm Case Fan (1500 RPM)", 55.0, 1.45, 1500.0, 114.0, 40.0, FanCurveShape::Linear, FanMountMode::FlushAnnulus},
        {"Typical 140mm Case Fan (1500 RPM)", 82.0, 1.60, 1500.0, 134.0, 44.0, FanCurveShape::Linear, FanMountMode::FlushAnnulus}
    };
}

void fitDarcyForchheimer(const std::vector<CfdPoint>& pts, double& a_out, double& b_out) {
    if (pts.empty()) {
        a_out = 0.0;
        b_out = 0.0;
        return;
    }
    if (pts.size() == 1) {
        double u = std::max(1e-6, pts[0].U_phys);
        a_out = 0.0;
        b_out = pts[0].dp_pa / (u * u);
        return;
    }
    // Least squares for dP = a*U + b*U^2
    double s11 = 0, s12 = 0, s22 = 0, rhs1 = 0, rhs2 = 0;
    for (const auto& p : pts) {
        double u = p.U_phys;
        double u2 = u * u;
        s11 += u * u;
        s12 += u * u2;
        s22 += u2 * u2;
        rhs1 += u * p.dp_pa;
        rhs2 += u2 * p.dp_pa;
    }
    double det = s11 * s22 - s12 * s12;
    if (std::abs(det) < 1e-18) {
        a_out = 0.0;
        b_out = rhs2 / std::max(1e-18, s22);
        return;
    }
    a_out = (s22 * rhs1 - s12 * rhs2) / det;
    b_out = (-s12 * rhs1 + s11 * rhs2) / det;
    if (a_out < 0.0) {
        a_out = 0.0;
        b_out = rhs2 / std::max(1e-18, s22);
    }
    if (b_out < 0.0) {
        b_out = 0.0;
        a_out = rhs1 / std::max(1e-18, s11);
    }
}

OperatingPoint solveOperatingPoint(const FanSpec& fan, double darcy_a, double forchheimer_b) {
    OperatingPoint op;
    op.darcy_a = darcy_a;
    op.forchheimer_b = forchheimer_b;

    const double A = fan.effectiveAreaM2();
    const double Q_max = fan.maxFlowM3s();
    if (A <= 0.0 || Q_max <= 0.0) return op;

    // Solve P_fan(q) - dP_grille(q) = 0 on q in [0, 1] by bisection
    auto diff_grille = [&](double q) {
        double U = (q * Q_max) / A;
        double dp_g = darcy_a * U + forchheimer_b * U * U;
        return fan.evalPressurePa(q) - dp_g;
    };

    double lo = 0.0, hi = 1.0;
    for (int it = 0; it < 60; ++it) {
        double mid = 0.5 * (lo + hi);
        if (diff_grille(mid) > 0.0) lo = mid;
        else hi = mid;
    }
    double q_op = 0.5 * (lo + hi);

    op.valid = true;
    op.q_cfm = q_op * fan.max_cfm;
    op.q_m3h = op.q_cfm * 1.6990108;
    op.flow_loss_pct = (1.0 - q_op) * 100.0;
    op.u_face_ms = (q_op * Q_max) / A;
    op.dp_pa = darcy_a * op.u_face_ms + forchheimer_b * op.u_face_ms * op.u_face_ms;
    op.dp_mmh2o = op.dp_pa / 9.80665;
    op.k_at_op = (op.u_face_ms > 1e-6) ? (op.dp_pa / (0.5 * 1.184 * op.u_face_ms * op.u_face_ms)) : 0.0;

    // Reference standard wire/honeycomb grille (K=1.0)
    auto diff_ref = [&](double q) {
        double U = (q * Q_max) / A;
        double dp_r = 0.5 * 1.184 * 1.0 * U * U;
        return fan.evalPressurePa(q) - dp_r;
    };
    double rlo = 0.0, rhi = 1.0;
    for (int it = 0; it < 60; ++it) {
        double mid = 0.5 * (rlo + rhi);
        if (diff_ref(mid) > 0.0) rlo = mid;
        else rhi = mid;
    }
    double q_ref = 0.5 * (rlo + rhi);
    op.ref_q_cfm = q_ref * fan.max_cfm;
    op.ref_loss_pct = (1.0 - q_ref) * 100.0;
    return op;
}
