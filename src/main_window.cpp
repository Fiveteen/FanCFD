#include "main_window.hpp"

#include <QApplication>
#include <QDateTime>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QMessageBox>
#include <QMetaObject>
#include <QScrollArea>
#include <QSplitter>
#include <QTabWidget>
#include <QTextBrowser>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrent>
#include <fstream>
#include <sstream>

Q_DECLARE_METATYPE(LbmStepUpdate)
Q_DECLARE_METATYPE(LbmRunResult)

namespace {

QString buildHelpHtml() {
    return QStringLiteral(R"HTML(
<html>
<head>
<style>
  body { font-family: sans-serif; line-height: 1.45; margin: 14px; }
  h2 { color: #3b82f6; border-bottom: 1px solid #444a58; padding-bottom: 4px; margin-top: 18px; }
  h3 { color: #10b981; margin-top: 12px; margin-bottom: 4px; }
  table { border-collapse: collapse; width: 100%; margin: 8px 0 14px 0; }
  th, td { border: 1px solid #4b5563; padding: 6px 8px; text-align: left; vertical-align: top; }
  th { background-color: rgba(59,130,246,0.18); }
  code { font-family: monospace; background: rgba(128,128,128,0.18); padding: 1px 4px; border-radius: 3px; }
</style>
</head>
<body>

<h2>1. Назначение и основные функции FanGrilleCFD</h2>
<p><b>FanGrilleCFD</b> выполняет полноценную 3D-аэродинамическую продувку напечатанных или проектируемых решёток вентиляторов (в формате <code>.stl</code>) с расчётом реального падения воздушного потока (CFM / м³/ч) и статического давления.</p>
<ul>
  <li><b>Загрузка и 3D-вокселизация STL:</b> поддержка Binary и ASCII STL. Вычисляет объёмную пористость (долю пустоты), прямую продуваемость по оси Z (line-of-sight), минимальный просвет по слоям, смоченную поверхность и гидравлический диаметр каналов <code>D_h</code>.</li>
  <li><b>3D CFD-решатель на GPU (OpenCL) и CPU (OpenMP):</b> метод решёточных уравнений Больцмана <code>D3Q19</code> (Regularized LBM) с подсеточной моделью турбулентности Смагоринского (LES), полушаговым граничным условием прилипания на стенках и неотражающим выходом.</li>
  <li><b>Аппроксимация Дарси–Форхгеймера и расчёт рабочей точки:</b> по нескольким скоростям продувки строится квадратичная кривая сопротивления <code>ΔP(U) = a·U + b·U²</code> и находится её пересечение с напорно-расходной кривой <code>P–Q</code> выбранного вентилятора.</li>
  <li><b>Живая визуализация и экспорт:</b> просмотр послойных XY-срезов, живая тепловая карта скоростей <code>|u|/U_вх</code> на XZ-срезе, график P–Q с эталонной сеткой <code>K=1.0</code>, сохранение графика в <code>PNG</code> и отчёта в <code>Markdown (.md)</code>.</li>
</ul>

<h2>2. Описание параметров расчётной области и решателя</h2>
<table>
  <tr><th>Параметр</th><th>Назначение и влияние на расчёт</th></tr>
  <tr>
    <td><b>Вычислительное устройство</b></td>
    <td>Выбор OpenCL GPU (рекомендуется — в 10–30 раз быстрее) либо резервного многопоточного CPU OpenMP.</td>
  </tr>
  <tr>
    <td><b>Режим области</b></td>
    <td>
      <b>Периодическая ячейка:</b> вырезает из центра STL повторяющийся блок (например 22×22 мм) с периодическими боковыми границами X/Y. Позволяет задавать сверхмелкий шаг <code>0.10–0.20 мм</code> и идеально подходит для гироидных, сотовых, шевронных и лабиринтных решёток.<br>
      <b>Полное круглое окно вентилятора:</b> моделирует весь проём диаметром <code>D_окна</code> без периодичности (для радиальных спиц, логотипов, несимметричных кожухов). Требует более крупного шага (обычно <code>0.45–0.70 мм</code>) под объём VRAM.
    </td>
  </tr>
  <tr>
    <td><b>Шаг вокселя (dx, мм)</b></td>
    <td>Размер кубической ячейки 3D-сетки. Меньше шаг = выше точность описания тонких перегородок и углов, но объём памяти растёт как <code>1/dx³</code>, а время счёта — как <code>1/dx⁴</code>. Оптимально: <code>0.125–0.200 мм</code> для периодической ячейки, <code>0.45–0.65 мм</code> для полного круга.</td>
  </tr>
  <tr>
    <td><b>Размер ячейки (XY, мм)</b></td>
    <td>Ширина и высота вырезаемого периодического блока в режиме «Периодическая ячейка». Должна быть кратна периоду рисунка решётки (например, <code>22.0 мм</code> для шага рисунка 11 мм).</td>
  </tr>
  <tr>
    <td><b>Направление потока</b></td>
    <td><b>+Z (вперёд)</b> или <b>-Z (обратно)</b> — проверка асимметричных решёток (жалюзи, конусы, ступенчатые каналы) на вдув и на выдув.</td>
  </tr>
  <tr>
    <td><b>Набор скоростей U (м/с)</b></td>
    <td>Список входных скоростей воздуха через запятую (например, <code>0.40, 0.80, 1.50</code>). По этим точкам строится зависимость <code>ΔP(U)</code>. Для плотных решёток достаточно диапазона <code>0.4–1.5 м/с</code>; для очень открытых можно добавить <code>2.5–4.0 м/с</code>.</td>
  </tr>
  <tr>
    <td><b>Шагов на скорость</b></td>
    <td>Длительность LBM-симуляции для каждой скорости. Минимум <code>3000–4500</code> шагов для установления перепада давления (в конце баланс расхода <code>u_вых/u_вх</code> должен быть близок к <code>1.00</code>).</td>
  </tr>
  <tr>
    <td><b>Скорость u_lat (Мах LBM)</b></td>
    <td>Безразмерная решёточная скорость на входе (число Маха в LBM). По умолчанию <code>0.012</code> — обеспечивает низкую сжимаемость и высокую устойчивость. Если расчёт расходится (NaN), уменьшите <code>u_lat</code> до <code>0.008–0.010</code>.</td>
  </tr>
</table>

<h2>3. Описание параметров вентилятора и монтажа</h2>
<table>
  <tr><th>Параметр</th><th>Назначение</th></tr>
  <tr>
    <td><b>Пресет вентилятора</b></td>
    <td>Готовые паспортные профили популярных вентиляторов (включая <b>ID-Cooling AT-120-K</b>, Phanteks T30, Arctic P12 Max, Noctua NF-A12x25) или выбор «Свой вентилятор».</td>
  </tr>
  <tr>
    <td><b>Макс. поток (CFM)</b></td>
    <td>Паспортный расход воздуха при свободном продуве без сопротивления (<code>1 CFM ≈ 1.699 м³/ч</code>).</td>
  </tr>
  <tr>
    <td><b>Макс. давление (мм H₂O)</b></td>
    <td>Максимальное статическое давление в упор (при нулевом расходе; <code>1 мм H₂O = 9.80665 Па</code>).</td>
  </tr>
  <tr>
    <td><b>Обороты (об/мин)</b></td>
    <td>Номинальная частота вращения крыльчатки (справочный параметр профиля).</td>
  </tr>
  <tr>
    <td><b>Диаметр окна / ступицы (мм)</b></td>
    <td>Внутренний диаметр обечайки рамки (для 120 мм вентилятора обычно <code>114 мм</code>) и диаметр центральной глухой ступицы ротора (обычно <code>40–44 мм</code>). Задают реальную площадь проходного сечения <code>A</code>, через которую пересчитываются <code>CFM ↔ U (м/с)</code>.</td>
  </tr>
  <tr>
    <td><b>Форма кривой P–Q</b></td>
    <td>
      <b>Типичная напорная (с кольцом / 9 лопастей):</b> реалистичная слегка S-образная/выпуклая характеристика.<br>
      <b>Линейная:</b> прямая от <code>P_max</code> к <code>Q_max</code> (консервативная оценка снизу).<br>
      <b>Выпуклая:</b> для высокоэффективных крыльчаток с малым провалом напора.
    </td>
  </tr>
  <tr>
    <td><b>Способ монтажа</b></td>
    <td>
      <b>Вплотную к вентилятору:</b> поток проходит только через кольцевую зону между ступицей и рамкой.<br>
      <b>С проставкой 5–10 мм:</b> за счёт зазора воздушная струя распределяется по всей площади круга <code>Ø D_окна</code>, снижая скорость на входе в сетку и уменьшая потери.
    </td>
  </tr>
</table>

<h2>4. Интерпретация результатов</h2>
<ul>
  <li><b>Потеря потока (%):</b> на сколько процентов упадёт производительность вентилятора при установке решётки. Для сравнения зелёным пунктиром показана эталонная проволочная/сотовая сетка с коэффициентом потерь <code>K = 1.0</code> (обычно 4–8% потерь).</li>
  <li><b>Прямая продуваемость по Z:</b> если она равна <code>0%</code>, воздух вынужден многократно разворачиваться внутри толщины сетки, что резко повышает коэффициент сопротивления <code>K</code> и падение расхода.</li>
</ul>

</body>
</html>
)HTML");
}

} // namespace

MainWindow::MainWindow(const QString& initial_stl, QWidget* parent)
    : QMainWindow(parent) {
    qRegisterMetaType<LbmStepUpdate>("LbmStepUpdate");
    qRegisterMetaType<LbmRunResult>("LbmRunResult");

    m_presets = defaultFanPresets();
    setupUi();
    populateDevices();

    connect(this, &MainWindow::sigLogLine, this, [this](const QString& line) {
        m_log_edit->appendPlainText(line);
    });

    connect(this, &MainWindow::sigStepUpdate, this,
            [this](int point_idx, int total_points, const LbmStepUpdate& upd) {
        int pct_per_pt = 100 / std::max(1, total_points);
        int pt_pct = static_cast<int>((100.0 * upd.step) / std::max(1, upd.max_steps));
        m_progress->setValue(std::min(99, point_idx * pct_per_pt + (pt_pct * pct_per_pt) / 100));
        m_status_lbl->setText(
            QString("Точка %1/%2 — шаг %3/%4 | ΔP = %5 Па (%6 мм H2O) | u_вых/u_вх = %7")
                .arg(point_idx + 1)
                .arg(total_points)
                .arg(upd.step)
                .arg(upd.max_steps)
                .arg(upd.dp_pa, 0, 'f', 2)
                .arg(upd.dp_mmh2o, 0, 'f', 2)
                .arg(upd.u_ratio, 0, 'f', 3));
        m_slice_view->setFlowSlice(upd.xz_slice);
    });

    connect(this, &MainWindow::sigPointFinished, this,
            [this](int, const LbmRunResult& res) {
        if (!res.ok) return;
        CfdPoint pt;
        pt.U_phys = res.U_phys;
        pt.dp_pa = res.dp_pa;
        pt.K_loss = res.K_loss;
        m_cfd_points.push_back(pt);

        int row = m_points_table->rowCount();
        m_points_table->insertRow(row);
        m_points_table->setItem(row, 0, new QTableWidgetItem(QString::number(res.U_phys, 'f', 2)));
        m_points_table->setItem(row, 1, new QTableWidgetItem(res.flow_dir > 0 ? "+Z" : "-Z"));
        m_points_table->setItem(row, 2, new QTableWidgetItem(QString::number(res.dp_pa, 'f', 2)));
        m_points_table->setItem(row, 3, new QTableWidgetItem(QString::number(res.dp_mmh2o, 'f', 3)));
        m_points_table->setItem(row, 4, new QTableWidgetItem(QString::number(res.K_loss, 'f', 2)));
        m_points_table->setItem(row, 5, new QTableWidgetItem(QString::number(res.elapsed_sec, 'f', 1) + " с"));

        recomputeOperatingPoint();
    });

    connect(this, &MainWindow::sigSweepFinished, this,
            [this](bool cancelled, const QString& err) {
        m_running = false;
        m_run_btn->setEnabled(true);
        m_stop_btn->setEnabled(false);
        m_voxelize_btn->setEnabled(true);
        if (cancelled) {
            m_progress->setValue(0);
            m_status_lbl->setText("Расчёт остановлен пользователем.");
            m_log_edit->appendPlainText("== Симуляция прервана пользователем ==");
        } else if (!err.isEmpty()) {
            m_status_lbl->setText("Ошибка: " + err);
            m_log_edit->appendPlainText("ОШИБКА: " + err);
            QMessageBox::warning(this, "Ошибка CFD-решателя", err);
        } else {
            m_progress->setValue(100);
            m_status_lbl->setText(
                QString("Готово: %1 CFM (падение −%2%) при %3 мм H2O")
                    .arg(m_op.q_cfm, 0, 'f', 1)
                    .arg(m_op.flow_loss_pct, 0, 'f', 1)
                    .arg(m_op.dp_mmh2o, 0, 'f', 2));
            m_log_edit->appendPlainText("== Продувка успешно завершена ==");
        }
    });

    if (!initial_stl.isEmpty() && QFileInfo::exists(initial_stl)) {
        loadStlFile(initial_stl);
    }
    recomputeOperatingPoint();
}

MainWindow::~MainWindow() {
    m_cancel_flag.store(true);
}

void MainWindow::setupUi() {
    setWindowTitle("FanGrilleCFD — 3D GPU LBM Аэродинамическая продувка решёток вентиляторов");
    resize(1400, 880);

    auto* central = new QWidget(this);
    setCentralWidget(central);
    auto* root_layout = new QHBoxLayout(central);
    root_layout->setContentsMargins(8, 8, 8, 8);

    auto* splitter = new QSplitter(Qt::Horizontal, central);
    root_layout->addWidget(splitter);

    // === ЛЕВАЯ ПАНЕЛЬ (параметры с подсказками) ===
    auto* left_scroll = new QScrollArea(splitter);
    left_scroll->setWidgetResizable(true);
    left_scroll->setMinimumWidth(395);
    left_scroll->setMaximumWidth(470);

    auto* left_widget = new QWidget(left_scroll);
    auto* left_lay = new QVBoxLayout(left_widget);
    left_lay->setSpacing(10);
    left_scroll->setWidget(left_widget);

    // 1. Группа STL
    auto* stl_grp = new QGroupBox("1. Геометрия решётки (STL)", left_widget);
    auto* stl_lay = new QVBoxLayout(stl_grp);
    auto* path_row = new QHBoxLayout();
    m_stl_path_edit = new QLineEdit(stl_grp);
    m_stl_path_edit->setPlaceholderText("Выберите .stl файл решётки вентилятора...");
    m_stl_path_edit->setToolTip("Путь к 3D-модели решётки в формате Binary или ASCII STL (единицы — миллиметры).");
    auto* browse_btn = new QPushButton("Обзор...", stl_grp);
    browse_btn->setToolTip("Открыть файл .stl с диска для анализа геометрии и продувки.");
    connect(browse_btn, &QPushButton::clicked, this, &MainWindow::onBrowseStl);
    path_row->addWidget(m_stl_path_edit, 1);
    path_row->addWidget(browse_btn);
    stl_lay->addLayout(path_row);
    m_mesh_info_lbl = new QLabel("STL-файл не загружен.", stl_grp);
    m_mesh_info_lbl->setWordWrap(true);
    stl_lay->addWidget(m_mesh_info_lbl);
    left_lay->addWidget(stl_grp);

    // 2. Группа CFD домена и решателя
    auto* cfd_grp = new QGroupBox("2. Область CFD и решатель (D3Q19 LBM LES)", left_widget);
    auto* cfd_form = new QFormLayout(cfd_grp);

    m_device_combo = new QComboBox(cfd_grp);
    m_device_combo->setToolTip("Вычислительное устройство: GPU через OpenCL (быстрее всего) или многопоточный CPU OpenMP.");
    cfd_form->addRow("Устройство расчёта:", m_device_combo);

    m_domain_mode_combo = new QComboBox(cfd_grp);
    m_domain_mode_combo->addItem("Периодическая ячейка (высокое разрешение)");
    m_domain_mode_combo->addItem("Полное круглое окно (без периодичности)");
    m_domain_mode_combo->setToolTip(
        "• Периодическая ячейка: вырезает повторяющийся элемент решётки с периодическими границами X/Y (высокая точность 0.125–0.20 мм).\n"
        "• Полное круглое окно: моделирует весь диаметр окна вентилятора (для радиальных или непериодических сеток).");
    connect(m_domain_mode_combo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &MainWindow::onDomainModeChanged);
    cfd_form->addRow("Режим области:", m_domain_mode_combo);

    m_dx_spin = new QDoubleSpinBox(cfd_grp);
    m_dx_spin->setRange(0.08, 1.50);
    m_dx_spin->setSingleStep(0.025);
    m_dx_spin->setDecimals(3);
    m_dx_spin->setValue(0.150);
    m_dx_spin->setSuffix(" мм");
    m_dx_spin->setToolTip(
        "Размер одного кубического вокселя сетки в миллиметрах.\n"
        "Меньше значение -> точнее тонкие стенки, но выше расход VRAM (~1/dx³) и время расчёта (~1/dx⁴).\n"
        "Рекомендуется: 0.125–0.200 мм (ячейка) или 0.45–0.65 мм (полное окно).");
    cfd_form->addRow("Шаг вокселя (dx):", m_dx_spin);

    m_cell_w_spin = new QDoubleSpinBox(cfd_grp);
    m_cell_w_spin->setRange(5.0, 140.0);
    m_cell_w_spin->setSingleStep(1.0);
    m_cell_w_spin->setDecimals(1);
    m_cell_w_spin->setValue(22.0);
    m_cell_w_spin->setSuffix(" мм");
    m_cell_w_spin->setToolTip(
        "Размер вырезаемой периодической области (X×Y) в миллиметрах.\n"
        "Должен быть кратен периоду повторяющегося узора сетки (например, 22.0 мм при шаге узора 11 мм).");
    cfd_form->addRow("Размер блока (XY):", m_cell_w_spin);

    m_dir_combo = new QComboBox(cfd_grp);
    m_dir_combo->addItem("+Z (вперёд)", +1);
    m_dir_combo->addItem("-Z (обратно)", -1);
    m_dir_combo->setToolTip("Направление продувки воздуха через толщину сетки: +Z или в обратную сторону (-Z) для проверки асимметричных каналов.");
    cfd_form->addRow("Направление потока:", m_dir_combo);

    m_vels_edit = new QLineEdit("0.40, 0.80, 1.50", cfd_grp);
    m_vels_edit->setToolTip(
        "Список входных скоростей воздуха (м/с) через запятую для построения кривой ΔP(U).\n"
        "По умолчанию: 0.40, 0.80, 1.50 м/с.");
    cfd_form->addRow("Скорости U (м/с):", m_vels_edit);

    m_steps_spin = new QSpinBox(cfd_grp);
    m_steps_spin->setRange(1500, 20000);
    m_steps_spin->setSingleStep(500);
    m_steps_spin->setValue(4500);
    m_steps_spin->setToolTip(
        "Число шагов по времени для каждой скорости.\n"
        "Обычно 4000–5000 шагов достаточно для установления стационарного перепада давления (u_вых/u_вх ≈ 1.0).");
    cfd_form->addRow("Шагов на скорость:", m_steps_spin);

    m_ulat_spin = new QDoubleSpinBox(cfd_grp);
    m_ulat_spin->setRange(0.005, 0.050);
    m_ulat_spin->setSingleStep(0.002);
    m_ulat_spin->setDecimals(3);
    m_ulat_spin->setValue(0.012);
    m_ulat_spin->setToolTip(
        "Безразмерная решёточная скорость на входе (число Маха в LBM).\n"
        "0.012 — оптимальный баланс скорости и устойчивости. При неустойчивости (NaN) уменьшите до 0.008–0.010.");
    cfd_form->addRow("Решёточная u_lat:", m_ulat_spin);

    m_voxelize_btn = new QPushButton("Вокселизировать и показать срезы", cfd_grp);
    m_voxelize_btn->setToolTip("Перестроить 3D-воксельную сетку с текущими параметрами и обновить пористость, D_h и срезы без запуска CFD.");
    connect(m_voxelize_btn, &QPushButton::clicked, this, &MainWindow::runVoxelizePreview);
    cfd_form->addRow(m_voxelize_btn);
    left_lay->addWidget(cfd_grp);

    // 3. Группа параметров вентилятора
    auto* fan_grp = new QGroupBox("3. Вентилятор (P–Q кривая и монтаж)", left_widget);
    auto* fan_form = new QFormLayout(fan_grp);

    m_fan_preset_combo = new QComboBox(fan_grp);
    for (const auto& p : m_presets) {
        m_fan_preset_combo->addItem(QString::fromStdString(p.name));
    }
    m_fan_preset_combo->addItem("Свой вентилятор");
    m_fan_preset_combo->setToolTip("Выберите готовую модель вентилятора или задайте паспортные характеристики вручную ниже.");
    connect(m_fan_preset_combo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &MainWindow::onPresetChanged);
    fan_form->addRow("Пресет:", m_fan_preset_combo);

    m_cfm_spin = new QDoubleSpinBox(fan_grp);
    m_cfm_spin->setRange(5.0, 500.0);
    m_cfm_spin->setDecimals(2);
    m_cfm_spin->setSuffix(" CFM");
    m_cfm_spin->setToolTip("Максимальный паспортный воздушный поток при свободном продуве (без нагрузки), CFM.");
    fan_form->addRow("Макс. поток:", m_cfm_spin);

    m_mmh2o_spin = new QDoubleSpinBox(fan_grp);
    m_mmh2o_spin->setRange(0.1, 30.0);
    m_mmh2o_spin->setDecimals(2);
    m_mmh2o_spin->setSuffix(" мм H2O");
    m_mmh2o_spin->setToolTip("Максимальное паспортное статическое давление (при нулевом расходе), мм вод. ст.");
    fan_form->addRow("Макс. давление:", m_mmh2o_spin);

    m_rpm_spin = new QDoubleSpinBox(fan_grp);
    m_rpm_spin->setRange(300, 15000);
    m_rpm_spin->setDecimals(0);
    m_rpm_spin->setSuffix(" об/мин");
    m_rpm_spin->setToolTip("Номинальная скорость вращения крыльчатки вентилятора (об/мин).");
    fan_form->addRow("Обороты:", m_rpm_spin);

    m_bore_spin = new QDoubleSpinBox(fan_grp);
    m_bore_spin->setRange(30.0, 250.0);
    m_bore_spin->setDecimals(1);
    m_bore_spin->setSuffix(" мм");
    m_bore_spin->setToolTip("Внутренний диаметр проходного окна в рамке вентилятора (для 120 мм вентилятора обычно 114 мм).");
    fan_form->addRow("Диаметр окна:", m_bore_spin);

    m_hub_spin = new QDoubleSpinBox(fan_grp);
    m_hub_spin->setRange(0.0, 120.0);
    m_hub_spin->setDecimals(1);
    m_hub_spin->setSuffix(" мм");
    m_hub_spin->setToolTip("Диаметр глухой центральной ступицы крыльчатки (обычно 40–44 мм для 120 мм вентилятора).");
    fan_form->addRow("Диаметр ступицы:", m_hub_spin);

    m_curve_combo = new QComboBox(fan_grp);
    m_curve_combo->addItem("Типичная SP (9 лопастей с кольцом)");
    m_curve_combo->addItem("Линейная (консервативная оценка)");
    m_curve_combo->addItem("Выпуклая (высоконапорный профиль)");
    m_curve_combo->setToolTip(
        "Аппроксимация формы напорной кривой P–Q вентилятора:\n"
        "• Типичная SP: P = Pmax·(1 - 0.65q - 0.35q²)\n"
        "• Линейная: P = Pmax·(1 - q)\n"
        "• Выпуклая: P = Pmax·(1 - q^1.6)");
    fan_form->addRow("Форма кривой P–Q:", m_curve_combo);

    m_mount_combo = new QComboBox(fan_grp);
    m_mount_combo->addItem("Вплотную (рабочее кольцо)");
    m_mount_combo->addItem("Через проставку 5–10 мм (полный круг)");
    m_mount_combo->setToolTip(
        "• Вплотную: воздух входит только в кольцевую область между ступицей и обечайкой.\n"
        "• Через проставку 5–10 мм: поток расширяется на весь круг диаметром окна, снижая потери.");
    fan_form->addRow("Способ монтажа:", m_mount_combo);

    onPresetChanged(0);
    for (auto* sb : {m_cfm_spin, m_mmh2o_spin, m_rpm_spin, m_bore_spin, m_hub_spin}) {
        connect(sb, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
                this, &MainWindow::onFanParamChanged);
    }
    connect(m_curve_combo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &MainWindow::onFanParamChanged);
    connect(m_mount_combo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &MainWindow::onFanParamChanged);

    left_lay->addWidget(fan_grp);

    // 4. Управление запуском
    auto* run_grp = new QGroupBox("4. Управление симуляцией", left_widget);
    auto* run_lay = new QVBoxLayout(run_grp);
    auto* btn_row = new QHBoxLayout();
    m_run_btn = new QPushButton("Запустить 3D CFD продувку", run_grp);
    m_run_btn->setMinimumHeight(36);
    m_run_btn->setStyleSheet("font-weight: bold;");
    m_run_btn->setToolTip("Выполнить серию 3D LBM CFD-расчётов для заданных скоростей и вычислить падение потока на вентиляторе.");
    m_stop_btn = new QPushButton("Стоп", run_grp);
    m_stop_btn->setMinimumHeight(36);
    m_stop_btn->setEnabled(false);
    m_stop_btn->setToolTip("Корректно остановить текущий CFD-расчёт.");
    connect(m_run_btn, &QPushButton::clicked, this, &MainWindow::onStartSimulation);
    connect(m_stop_btn, &QPushButton::clicked, this, &MainWindow::onStopSimulation);
    btn_row->addWidget(m_run_btn, 2);
    btn_row->addWidget(m_stop_btn, 1);
    run_lay->addLayout(btn_row);

    m_progress = new QProgressBar(run_grp);
    m_progress->setRange(0, 100);
    m_progress->setValue(0);
    run_lay->addWidget(m_progress);

    m_status_lbl = new QLabel("Готово к работе.", run_grp);
    m_status_lbl->setWordWrap(true);
    run_lay->addWidget(m_status_lbl);
    left_lay->addWidget(run_grp);
    left_lay->addStretch(1);

    // === ПРАВАЯ ПАНЕЛЬ (Вкладки) ===
    auto* tabs = new QTabWidget(splitter);

    // Вкладка 1: Кривая P-Q и итоги
    auto* tab1 = new QWidget(tabs);
    auto* t1_lay = new QVBoxLayout(tab1);
    m_chart = new PqChartWidget(tab1);
    t1_lay->addWidget(m_chart, 3);

    m_kpi_lbl = new QLabel("Загрузите STL-файл и нажмите «Запустить 3D CFD продувку», чтобы определить рабочую точку вентилятора.", tab1);
    m_kpi_lbl->setWordWrap(true);
    m_kpi_lbl->setFrameStyle(QFrame::StyledPanel | QFrame::Plain);
    m_kpi_lbl->setMargin(10);
    t1_lay->addWidget(m_kpi_lbl);

    m_points_table = new QTableWidget(0, 6, tab1);
    m_points_table->setHorizontalHeaderLabels({
        "U (м/с)", "Напр.", "ΔP (Па)", "ΔP (мм H2O)", "Коэф. потерь K", "Время расчёта"
    });
    m_points_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    m_points_table->setMaximumHeight(160);
    t1_lay->addWidget(m_points_table, 1);

    auto* exp_row = new QHBoxLayout();
    auto* save_png_btn = new QPushButton("Сохранить график (PNG)...", tab1);
    save_png_btn->setToolTip("Сохранить текущий график P–Q и рабочей точки в изображение PNG.");
    auto* exp_md_btn = new QPushButton("Экспорт отчёта (.md)...", tab1);
    exp_md_btn->setToolTip("Сохранить подробный текстовый отчёт с таблицей расчётов и рабочей точкой в формате Markdown.");
    connect(save_png_btn, &QPushButton::clicked, this, &MainWindow::onSavePng);
    connect(exp_md_btn, &QPushButton::clicked, this, &MainWindow::onExportMarkdown);
    exp_row->addStretch(1);
    exp_row->addWidget(save_png_btn);
    exp_row->addWidget(exp_md_btn);
    t1_lay->addLayout(exp_row);
    tabs->addTab(tab1, "Кривая P–Q и рабочая точка");

    // Вкладка 2: Срезы и живое поле скоростей
    auto* tab2 = new QWidget(tabs);
    auto* t2_lay = new QVBoxLayout(tab2);
    m_slice_view = new SliceViewWidget(tab2);
    t2_lay->addWidget(m_slice_view, 1);
    auto* z_row = new QHBoxLayout();
    m_z_slider_lbl = new QLabel("Слой Z: 0", tab2);
    m_z_slider = new QSlider(Qt::Horizontal, tab2);
    m_z_slider->setRange(0, 0);
    m_z_slider->setToolTip("Перемещение по толщине решётки (ось Z) для осмотра внутренних каналов.");
    connect(m_z_slider, &QSlider::valueChanged, this, [this](int z) {
        m_slice_view->setZSlice(z);
        if (m_grid_ready) {
            m_z_slider_lbl->setText(QString("Слой Z: %1/%2 (%3 мм)")
                                        .arg(z + 1)
                                        .arg(m_grid.nz)
                                        .arg((z + 0.5) * m_grid.dx_mm, 0, 'f', 2));
        }
    });
    z_row->addWidget(m_z_slider_lbl);
    z_row->addWidget(m_z_slider, 1);
    t2_lay->addLayout(z_row);
    tabs->addTab(tab2, "Срезы геометрии и поле скоростей CFD");

    // Вкладка 3: Журнал решателя
    auto* tab3 = new QWidget(tabs);
    auto* t3_lay = new QVBoxLayout(tab3);
    m_log_edit = new QPlainTextEdit(tab3);
    m_log_edit->setReadOnly(true);
    QFont mono("Monospace");
    mono.setStyleHint(QFont::TypeWriter);
    m_log_edit->setFont(mono);
    t3_lay->addWidget(m_log_edit);
    tabs->addTab(tab3, "Журнал расчёта");

    // Вкладка 4: Подробная справка по функциям и параметрам
    auto* help_browser = new QTextBrowser(tabs);
    help_browser->setOpenExternalLinks(true);
    help_browser->setHtml(buildHelpHtml());
    tabs->addTab(help_browser, "Справка: функции и параметры");

    splitter->addWidget(left_scroll);
    splitter->addWidget(tabs);
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);
}

void MainWindow::populateDevices() {
    m_devices = enumerateComputeDevices();
    m_device_combo->clear();
    for (const auto& d : m_devices) {
        m_device_combo->addItem(QString::fromStdString(d.name + " — " + d.details));
    }
}

void MainWindow::onBrowseStl() {
    QString path = QFileDialog::getOpenFileName(
        this, "Открыть STL-файл решётки вентилятора", QDir::homePath(), "STL-файлы (*.stl *.STL);;Все файлы (*)");
    if (!path.isEmpty()) {
        loadStlFile(path);
    }
}

bool MainWindow::loadStlFile(const QString& path) {
    std::string err;
    StlMesh loaded;
    if (!loaded.load(path.toStdString(), err)) {
        QMessageBox::critical(this, "Ошибка загрузки STL", QString::fromStdString(err));
        return false;
    }
    m_mesh = std::move(loaded);
    m_mesh_loaded = true;
    m_stl_path_edit->setText(path);
    m_log_edit->appendPlainText(
        QString("Загружен STL: %1 (%2 треугольников, %3 × %4 × %5 мм, объём %6 мм³)")
            .arg(path)
            .arg(m_mesh.tris.size())
            .arg(m_mesh.sizeX(), 0, 'f', 2)
            .arg(m_mesh.sizeY(), 0, 'f', 2)
            .arg(m_mesh.sizeZ(), 0, 'f', 2)
            .arg(m_mesh.volume_mm3, 0, 'f', 1));
    runVoxelizePreview();
    return true;
}

VoxelConfig MainWindow::currentVoxelConfig() const {
    VoxelConfig vc;
    vc.mode = (m_domain_mode_combo->currentIndex() == 0) ? DomainMode::PeriodicUnitCell : DomainMode::FullBore;
    vc.dx_mm = m_dx_spin->value();
    vc.cell_width_mm = m_cell_w_spin->value();
    vc.cell_height_mm = m_cell_w_spin->value();
    vc.bore_diam_mm = m_bore_spin->value();
    vc.hub_diam_mm = (m_mount_combo->currentIndex() == 0) ? m_hub_spin->value() : 0.0;
    return vc;
}

void MainWindow::runVoxelizePreview() {
    if (!m_mesh_loaded) return;
    VoxelConfig vc = currentVoxelConfig();
    if (vc.mode == DomainMode::FullBore && vc.dx_mm < 0.35) {
        double est_n = (vc.bore_diam_mm / vc.dx_mm) * (vc.bore_diam_mm / vc.dx_mm) * (m_mesh.sizeZ() / vc.dx_mm + 80);
        if (est_n > 20e6) {
            m_dx_spin->setValue(0.50);
            vc.dx_mm = 0.50;
            m_log_edit->appendPlainText("Примечание: шаг dx автоматически увеличен до 0.50 мм для полного окна, чтобы сетка поместилась в VRAM GPU.");
        }
    }
    m_grid = voxelizeStl(m_mesh, vc);
    m_grid_ready = true;
    m_slice_view->setVoxelGrid(m_grid);
    m_z_slider->setRange(0, std::max(0, m_grid.nz - 1));
    m_z_slider->setValue(m_grid.nz / 2);
    m_z_slider_lbl->setText(QString("Слой Z: %1/%2 (%3 мм)")
                                .arg(m_grid.nz / 2 + 1)
                                .arg(m_grid.nz)
                                .arg((m_grid.nz / 2 + 0.5) * m_grid.dx_mm, 0, 'f', 2));
    updateGeometryLabels();
}

void MainWindow::updateGeometryLabels() {
    if (!m_mesh_loaded || !m_grid_ready) return;
    m_mesh_info_lbl->setText(
        QString("<b>Треугольников:</b> %1 | <b>Габариты:</b> %2 × %3 × %4 мм<br>"
                "<b>Сетка:</b> %5 × %6 × %7 (dx=%8 мм)<br>"
                "<b>3D-пористость:</b> %9% | <b>Прямой просвет Z:</b> %10% | <b>Мин. слой Z:</b> %11%<br>"
                "<b>Гидравлический диаметр D_h:</b> %12 мм")
            .arg(m_mesh.tris.size())
            .arg(m_mesh.sizeX(), 0, 'f', 1)
            .arg(m_mesh.sizeY(), 0, 'f', 1)
            .arg(m_mesh.sizeZ(), 0, 'f', 1)
            .arg(m_grid.nx).arg(m_grid.ny).arg(m_grid.nz)
            .arg(m_grid.dx_mm, 0, 'f', 3)
            .arg(m_grid.porosity * 100.0, 0, 'f', 1)
            .arg(m_grid.los_open_frac * 100.0, 0, 'f', 2)
            .arg(m_grid.min_z_open_frac * 100.0, 0, 'f', 1)
            .arg(m_grid.hydraulic_diam_mm, 0, 'f', 2));
}

void MainWindow::onDomainModeChanged(int idx) {
    bool is_unit = (idx == 0);
    m_cell_w_spin->setEnabled(is_unit);
    if (is_unit && m_dx_spin->value() > 0.30) {
        m_dx_spin->setValue(0.150);
    } else if (!is_unit && m_dx_spin->value() < 0.40) {
        m_dx_spin->setValue(0.500);
    }
    if (m_mesh_loaded) runVoxelizePreview();
}

void MainWindow::onPresetChanged(int idx) {
    if (idx < 0 || idx >= static_cast<int>(m_presets.size())) return;
    const auto& p = m_presets[idx];
    m_cfm_spin->blockSignals(true);
    m_mmh2o_spin->blockSignals(true);
    m_rpm_spin->blockSignals(true);
    m_bore_spin->blockSignals(true);
    m_hub_spin->blockSignals(true);
    m_curve_combo->blockSignals(true);
    m_mount_combo->blockSignals(true);

    m_cfm_spin->setValue(p.max_cfm);
    m_mmh2o_spin->setValue(p.max_mmh2o);
    m_rpm_spin->setValue(p.rpm);
    m_bore_spin->setValue(p.bore_diam_mm);
    m_hub_spin->setValue(p.hub_diam_mm);
    m_curve_combo->setCurrentIndex(static_cast<int>(p.curve_shape));
    m_mount_combo->setCurrentIndex(static_cast<int>(p.mount_mode));

    m_cfm_spin->blockSignals(false);
    m_mmh2o_spin->blockSignals(false);
    m_rpm_spin->blockSignals(false);
    m_bore_spin->blockSignals(false);
    m_hub_spin->blockSignals(false);
    m_curve_combo->blockSignals(false);
    m_mount_combo->blockSignals(false);

    recomputeOperatingPoint();
}

void MainWindow::onFanParamChanged() {
    recomputeOperatingPoint();
}

FanSpec MainWindow::currentFanSpec() const {
    FanSpec f;
    f.name = m_fan_preset_combo->currentText().toStdString();
    f.max_cfm = m_cfm_spin->value();
    f.max_mmh2o = m_mmh2o_spin->value();
    f.rpm = m_rpm_spin->value();
    f.bore_diam_mm = m_bore_spin->value();
    f.hub_diam_mm = m_hub_spin->value();
    f.curve_shape = static_cast<FanCurveShape>(m_curve_combo->currentIndex());
    f.mount_mode = static_cast<FanMountMode>(m_mount_combo->currentIndex());
    return f;
}

void MainWindow::recomputeOperatingPoint() {
    if (!m_chart) return;
    FanSpec fan = currentFanSpec();
    if (m_cfd_points.empty()) {
        m_op = OperatingPoint{};
        m_chart->setData(fan, m_op, m_cfd_points);
        return;
    }
    double a = 0.0, b = 0.0;
    fitDarcyForchheimer(m_cfd_points, a, b);
    m_op = solveOperatingPoint(fan, a, b);
    m_chart->setData(fan, m_op, m_cfd_points);

    if (m_op.valid) {
        m_kpi_lbl->setText(
            QString("<b>Рабочий поток:</b> <span style='font-size:14px; color:#ef4444;'>%1 CFM (%2 м³/ч)</span> "
                    "&nbsp;|&nbsp; <b>Ожидаемое падение потока:</b> <span style='font-size:14px; color:#ef4444;'>−%3%</span> "
                    "(от %4 CFM)<br>"
                    "<b>Рабочее давление:</b> %5 мм H2O (%6 Па) &nbsp;|&nbsp; "
                    "<b>Рабочая площадь:</b> %7 см² &nbsp;|&nbsp; "
                    "<b>Дарси–Форхгеймер:</b> ΔP(U) = %8·U + %9·U² Па &nbsp;|&nbsp; "
                    "<b>Эталонная сотовая/проволочная сетка (K=1.0):</b> %10 CFM (−%11%)")
                .arg(m_op.q_cfm, 0, 'f', 1)
                .arg(m_op.q_m3h, 0, 'f', 1)
                .arg(m_op.flow_loss_pct, 0, 'f', 1)
                .arg(fan.max_cfm, 0, 'f', 1)
                .arg(m_op.dp_mmh2o, 0, 'f', 2)
                .arg(m_op.dp_pa, 0, 'f', 1)
                .arg(fan.effectiveAreaM2() * 1e4, 0, 'f', 1)
                .arg(m_op.darcy_a, 0, 'f', 2)
                .arg(m_op.forchheimer_b, 0, 'f', 2)
                .arg(m_op.ref_q_cfm, 0, 'f', 1)
                .arg(m_op.ref_loss_pct, 0, 'f', 1));
    }
}

void MainWindow::onStartSimulation() {
    if (!m_mesh_loaded) {
        QMessageBox::information(this, "Нет STL", "Сначала загрузите STL-файл решётки.");
        return;
    }
    if (m_running) return;

    runVoxelizePreview();

    std::vector<double> vels;
    {
        QStringList parts = m_vels_edit->text().split(',', Qt::SkipEmptyParts);
        for (const QString& s : parts) {
            bool ok = false;
            double v = s.trimmed().toDouble(&ok);
            if (ok && v > 0.01 && v < 30.0) vels.push_back(v);
        }
    }
    if (vels.empty()) {
        QMessageBox::warning(this, "Некорректные скорости", "Укажите хотя бы одну положительную скорость в м/с (например: 0.40, 0.80, 1.50).");
        return;
    }

    int dev_idx = std::clamp(m_device_combo->currentIndex(), 0, static_cast<int>(m_devices.size()) - 1);
    ComputeDevice dev = m_devices[dev_idx];
    int flow_dir = m_dir_combo->currentData().toInt();
    int max_steps = m_steps_spin->value();
    double u_lat = m_ulat_spin->value();
    bool full_bore = (m_domain_mode_combo->currentIndex() == 1);
    VoxelGrid grid_copy = m_grid;

    m_cfd_points.clear();
    m_points_table->setRowCount(0);
    m_op = OperatingPoint{};
    m_chart->setData(currentFanSpec(), m_op, m_cfd_points);
    m_slice_view->clearFlowSlice();
    m_cancel_flag.store(false);
    m_running = true;
    m_run_btn->setEnabled(false);
    m_stop_btn->setEnabled(true);
    m_voxelize_btn->setEnabled(false);
    m_progress->setValue(0);
    m_log_edit->appendPlainText(QString("== Запуск CFD-продувки (%1 скоростей) на %2 ==")
                                    .arg(vels.size())
                                    .arg(QString::fromStdString(dev.name)));

    auto future = QtConcurrent::run([this, grid_copy, dev, vels, flow_dir, max_steps, u_lat, full_bore]() {
        const int n_pts = static_cast<int>(vels.size());
        for (int i = 0; i < n_pts; ++i) {
            if (m_cancel_flag.load()) {
                emit sigSweepFinished(true, QString());
                return;
            }
            LbmRunConfig rc;
            rc.U_phys = vels[i];
            rc.Vt_phys = 0.0;
            rc.flow_dir = flow_dir;
            rc.u_lat = u_lat;
            rc.max_steps = max_steps;
            rc.full_bore_mode = full_bore;

            LbmRunResult res = runLbmSimulation(
                grid_copy, rc, dev, m_cancel_flag,
                [this, i, n_pts](const LbmStepUpdate& upd) {
                    emit sigStepUpdate(i, n_pts, upd);
                },
                [this](const std::string& msg) {
                    emit sigLogLine(QString::fromStdString(msg));
                });

            if (res.cancelled) {
                emit sigSweepFinished(true, QString());
                return;
            }
            if (!res.ok) {
                emit sigSweepFinished(false, QString::fromStdString(res.error));
                return;
            }
            emit sigPointFinished(i, res);
        }
        emit sigSweepFinished(false, QString());
    });
    (void)future;
}

void MainWindow::onStopSimulation() {
    if (m_running) {
        m_cancel_flag.store(true);
        m_status_lbl->setText("Остановка расчёта...");
    }
}

void MainWindow::onSavePng() {
    QString path = QFileDialog::getSaveFileName(
        this, "Сохранить график P–Q", QDir::homePath() + "/pq_curve.png", "Изображение PNG (*.png)");
    if (!path.isEmpty()) {
        if (m_chart->savePng(path)) {
            m_status_lbl->setText("График сохранён: " + path);
        }
    }
}

void MainWindow::onExportMarkdown() {
    if (!m_op.valid) {
        QMessageBox::information(this, "Нет результатов", "Сначала выполните CFD-продувку.");
        return;
    }
    QString path = QFileDialog::getSaveFileName(
        this, "Экспорт аэродинамического отчёта", QDir::homePath() + "/grille_cfd_report.md", "Markdown (*.md)");
    if (path.isEmpty()) return;

    FanSpec fan = currentFanSpec();
    std::ofstream ofs(path.toStdString());
    ofs << "# Отчёт 3D CFD-продувки решётки вентилятора (FanGrilleCFD)\n\n";
    ofs << "- **STL-файл:** `" << m_mesh.path << "`\n";
    ofs << "- **Габариты модели:** " << m_mesh.sizeX() << " × " << m_mesh.sizeY() << " × " << m_mesh.sizeZ() << " мм\n";
    ofs << "- **Объёмная 3D-пористость:** " << (m_grid.porosity * 100.0) << "%\n";
    ofs << "- **Прямая продуваемость по оси Z:** " << (m_grid.los_open_frac * 100.0) << "%\n";
    ofs << "- **Гидравлический диаметр (D_h):** " << m_grid.hydraulic_diam_mm << " мм\n";
    ofs << "- **Сетка CFD:** шаг dx = " << m_grid.dx_mm << " мм (" << m_grid.nx << "×" << m_grid.ny << "×" << m_grid.nz << ")\n\n";
    ofs << "## Результаты 3D LBM-симуляции\n\n";
    ofs << "| U (м/с) | ΔP (Па) | ΔP (мм H2O) | Коэф. сопротивления K |\n|---:|---:|---:|---:|\n";
    for (const auto& p : m_cfd_points) {
        ofs << "| " << p.U_phys << " | " << p.dp_pa << " | " << (p.dp_pa / 9.80665) << " | " << p.K_loss << " |\n";
    }
    ofs << "\n**Аппроксимация Дарси–Форхгеймера:** `ΔP(U) = " << m_op.darcy_a << "·U + " << m_op.forchheimer_b << "·U²` [Па]\n\n";
    ofs << "## Рабочая точка с вентилятором (" << fan.name << ")\n\n";
    ofs << "- **Свободный поток:** " << fan.max_cfm << " CFM\n";
    ofs << "- **Макс. статическое давление:** " << fan.max_mmh2o << " мм H2O\n";
    ofs << "- **Ожидаемый рабочий поток:** **" << m_op.q_cfm << " CFM** (" << m_op.q_m3h << " м³/ч)\n";
    ofs << "- **Падение потока:** **−" << m_op.flow_loss_pct << "%**\n";
    ofs << "- **Рабочее статическое давление:** " << m_op.dp_mmh2o << " мм H2O (" << m_op.dp_pa << " Па)\n";
    ofs << "- **Эталонная сотовая/проволочная сетка (K=1.0):** " << m_op.ref_q_cfm << " CFM (−" << m_op.ref_loss_pct << "%)\n";
    m_status_lbl->setText("Отчёт сохранён: " + path);
}
