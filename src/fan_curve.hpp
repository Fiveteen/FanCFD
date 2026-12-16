#pragma once

#include <string>
#include <vector>

/// Форма напорно-расходной (P-Q) характеристики вентилятора.
enum class FanCurveShape {
    TypicalSP = 0,  ///< Типичная для напорных 9-лопастных вентиляторов с кольцом: P = Pmax*(1 - 0.65q - 0.35q^2)
    Linear    = 1,  ///< Линейная (консервативная оценка): P = Pmax*(1 - q)
    Convex    = 2   ///< Выпуклая (высокоэффективные лопасти): P = Pmax*(1 - q^1.6)
};

/// Способ установки решётки относительно вентилятора (определяет рабочую площадь потока).
enum class FanMountMode {
    FlushAnnulus = 0,  ///< Вплотную к рамке: воздух идёт через кольцевую зону pi*(R_окна^2 - R_ступицы^2)
    SpacedFullBore = 1 ///< Через проставку 5-10 мм: поток успевает занять весь круг pi*R_окна^2
};

/// Паспортные аэродинамические характеристики вентилятора.
struct FanSpec {
    std::string name = "ID-Cooling AT-120-K (120 мм, 3000 об/мин)";
    double max_cfm = 83.0;         ///< Максимальный расход при свободном выхлопе, CFM
    double max_mmh2o = 5.04;       ///< Максимальное статическое давление (нулевой расход), мм H2O
    double rpm = 3000.0;           ///< Частота вращения крыльчатки, об/мин
    double bore_diam_mm = 114.0;   ///< Внутренний диаметр проходного канала рамки, мм
    double hub_diam_mm = 42.0;     ///< Диаметр центральной ступицы ротора, мм
    FanCurveShape curve_shape = FanCurveShape::TypicalSP;
    FanMountMode mount_mode = FanMountMode::FlushAnnulus;

    double maxFlowM3s() const { return max_cfm * 0.0283168466 / 60.0; }
    double maxPressurePa() const { return max_mmh2o * 9.80665; }
    /// Вычисляет эффективную площадь проходного сечения в м^2 с учётом способа монтажа.
    double effectiveAreaM2() const;
    /// Возвращает статическое давление вентилятора (Па) при доле расхода q_frac в [0, 1].
    double evalPressurePa(double q_frac) const;
};

/// Возвращает список встроенных профилей популярных вентиляторов.
std::vector<FanSpec> defaultFanPresets();

/// Одна точка перепада давления, полученная в CFD-симуляции.
struct CfdPoint {
    double U_phys = 0.0;
    double dp_pa = 0.0;
    double K_loss = 0.0;
};

/// Найденная рабочая точка системы «вентилятор + решётка».
struct OperatingPoint {
    bool valid = false;
    double darcy_a = 0.0;       ///< Вязкий коэффициент Дарси a: dP = a*U + b*U^2 [Па]
    double forchheimer_b = 0.0; ///< Инерционный коэффициент Форхгеймера b [Па/(м/с)^2]
    double q_cfm = 0.0;         ///< Ожидаемый расход с сеткой, CFM
    double q_m3h = 0.0;         ///< Ожидаемый расход с сеткой, м³/ч
    double flow_loss_pct = 0.0; ///< Процент потери воздушного потока, %
    double dp_pa = 0.0;         ///< Статическое давление в рабочей точке, Па
    double dp_mmh2o = 0.0;      ///< Статическое давление в рабочей точке, мм H2O
    double u_face_ms = 0.0;     ///< Средняя скорость потока перед сеткой в рабочей точке, м/с
    double k_at_op = 0.0;       ///< Коэффициент сопротивления K в рабочей точке

    // Эталонная проволочная/сотовая решётка (K = 1.0) для сравнения
    double ref_q_cfm = 0.0;
    double ref_loss_pct = 0.0;
};

/// Аппроксимирует набор точек (U, dP) квадратичным законом Дарси-Форхгеймера dP(U) = a*U + b*U^2.
void fitDarcyForchheimer(const std::vector<CfdPoint>& pts, double& a_out, double& b_out);

/// Находит точку пересечения напорной кривой вентилятора и кривой сопротивления решётки.
OperatingPoint solveOperatingPoint(const FanSpec& fan, double darcy_a, double forchheimer_b);
