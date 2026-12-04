/**
 * =====================================================================
 *  BANG TAI PHAN LOAI TU DONG - Raspberry Pi Pico 2 W (VL53L1X)
 * =====================================================================
 *  Phan cung:
 *    - ToF 1 (VL53L1X) : I2C0  SDA=GP0, SCL=GP1, LPN=GP2 -> Tram 1
 *    - ToF 2 (VL53L1X) : I2C1  SDA=GP6, SCL=GP7, LPN=GP8 -> Tram 2
 *    - Servo T1/T2     : GP10/GP11 PWM 50 Hz (nguon 5V rieng, GND chung)
 *    - LM393 T1/T2 DO  : GP12/GP13 - xac nhan phoi tai vi tri day
 *    - Nut nhan & Relay: Khai bao trong control_panel.h (GP19, GP20, GP21, GP26)
 *
 *  Logic:
 *    - 2 tram chay DOC LAP va DONG THOI, khong chan CPU (Non-blocking).
 *    - Tram 1 day L; tram 2 day S. ToF chot kich thuoc, LM393 xac nhan vi tri,
 *      servo day trong on_time_ms roi ve HOME. Mat ToF/tam dung -> HOME.
 *    - Size M di thang; phep do loi/ngoai khoang khong duoc day.
 *    - Nguong va thoi gian gat co the chinh truc tiep tu Web Dashboard.
 *    - Co bo dem san pham phan loai, loc nhieu (debounce), chong day lap.
 * =====================================================================
 */
#include <stdio.h>
#include <string.h>
#include "pico/stdlib.h"
#include "hardware/i2c.h"
#include "hardware/pwm.h"
#include "hardware/clocks.h"
#include "hardware/flash.h"
#include "hardware/sync.h"
#include "pico/cyw43_arch.h"
#include "pico/flash.h"
#include "pico/multicore.h"
#include "pico/util/queue.h"
#include "pegatron_monitor.h"
#include "pegatron_local_config.h"
#include "vl53l1x.h"
#include "station1_servo_trial_logic.h"

#ifndef USE_SORTER_ENGINE
#define USE_SORTER_ENGINE 1
#endif

#if USE_SORTER_ENGINE
#include "sorter_fsm.h"
#include "calib_math.h"
#include "belt_speed.h"
#include "control_panel.h"
#endif

// ======================= CAU HINH CHAN =======================
#define TOF1_I2C i2c0
#define TOF1_SDA_PIN 0
#define TOF1_SCL_PIN 1
#define TOF1_XSHUT_PIN 2 // Chan LPN/XSHUT ToF tram 1 (pin vat ly 4)

#define TOF2_I2C i2c1
#define TOF2_SDA_PIN 6
#define TOF2_SCL_PIN 7
#define TOF2_XSHUT_PIN 8 // Chan LPN/XSHUT ToF tram 2 (pin vat ly 11)

#define SOL1_PIN 10 // Servo tram 1
#define SOL2_PIN 11 // Servo tram 2; chung PWM slice voi GP10
#define LM393_1_PIN 12
#define LM393_2_PIN 13

static_assert(RELAY_ACTIVE_LEVEL >= -1 && RELAY_ACTIVE_LEVEL <= 1, "RELAY_ACTIVE_LEVEL phai la -1, 0 hoac 1");

#ifndef ENABLE_WIFI
#define ENABLE_WIFI 1 // 0: tam bo Wi-Fi/MQTT, chay doc lap
#endif

#define I2C_BAUDRATE (50 * 1000) // 50 kHz: chong nhieu EMI dong co bang tai tot hon 100 kHz

// ===== Servo + LM393 hai tram =====
#define LM393_ACTIVE_LOW 1 // 1: co vat -> DO=0. Do bang dong ho roi doi 0/1 neu nguoc.
// Co cau banh rang - thanh rang: Z=20, D=6cm, hanh trinh day ~7cm (~134 deg), SG90 5-6V
#define SERVO1_HOME_US 600       // Tram 1 XUNG_BAT_DAU: vi tri goc thu gon (~9 deg)
#define SERVO1_PUSH_US 2100      // Tram 1 XUNG_DAY_RA: 1880 + 220us (~+1cm -> tong ~7cm)
#define SERVO2_HOME_US 600       // Tram 2 XUNG_BAT_DAU (tinh chinh rieng neu co khi lech)
#define SERVO2_PUSH_US 2100      // Tram 2 XUNG_DAY_RA: ~7cm
#define SERVO_INIT_MS 250        // TRE_KHOI_DONG: on dinh vi tri goc khi boot
#define SERVO_PUSH_MS 300        // TRE_DAY_RA: du thoi gian day het 7cm va dut khoat
#define SERVO_RECOVER_MS 300     // TRE_THU_VE: thu het 7cm ve goc roi ngat xung giu (detach)
#define SERVO_MANUAL_POWER_PRECHARGE_MS 150 // Cho relay MY4 + Buck 2 len du 5V khi test tu IDLE
#define SERVO_MIN_US 500         // Dai xung rong SG90 (500us - 2500us)
#define SERVO_MAX_US 2500        // SG90 toi da ~2500us; kiem tra co khi truoc khi tang PUSH
#define LM393_CLEAR_MS 30        // Phoi da xu ly phai roi LM393 >= ms nay truoc khi nhan phoi tiep
#define LM393_STABLE_MS 10       // LM393 phai on dinh ACTIVE >= ms nay (chong nhieu)
#define LM393_WAIT_LIMIT_MS 4000 // Qua 4s tu luc ToF chot -> tu bo ve cu (khong khoa tram)
static_assert(SERVO1_HOME_US >= SERVO_MIN_US && SERVO1_HOME_US <= SERVO_MAX_US, "HOME1 ngoai khoang an toan");
static_assert(SERVO1_PUSH_US >= SERVO_MIN_US && SERVO1_PUSH_US <= SERVO_MAX_US, "PUSH1 ngoai khoang an toan");
static_assert(SERVO2_HOME_US >= SERVO_MIN_US && SERVO2_HOME_US <= SERVO_MAX_US, "HOME2 ngoai khoang an toan");
static_assert(SERVO2_PUSH_US >= SERVO_MIN_US && SERVO2_PUSH_US <= SERVO_MAX_US, "PUSH2 ngoai khoang an toan");

// ======================= THAM SO HE THONG =======================
#define BELT_CLEAR_MIN_MM 80    // Mat bang tai 85-90mm; >= 80mm moi cho nhan phoi tiep
#define DEBOUNCE_COUNT 2        // So mau lien tiep trong khoang size de xac nhan phoi
#define CLEAR_COUNT 1           // So mau lien tiep thay mat bang tai de chong kich lap
#define SENSOR_RETRY_MS 300     // Thu khoi tao lai cam bien nhanh neu nhieu I2C khi dong co chay
#define SENSOR_RECOVER_MS 220   // Phuc hoi nhe I2C + clearInterrupt truoc khi reset cung ToF
#define SENSOR_TIMEOUT_MS 800   // Timeout tin hieu cam bien
#define PRINT_PERIOD_MS 500     // Chu ky in trang thai (500ms de khong troi log su kien)
#define QUEUE_SIZE 8            // So luong vat toi da trong hang doi tre di chuyen
#define MAX_VALID_RANGE_MM 4000 // Khoang cach do toi da hop le cua VL53L1X (4m)

#if !USE_SORTER_ENGINE
#error "Tram 1 dung SG90 + LM393, can USE_SORTER_ENGINE=1 (tranh 2 co che cung dieu khien GP10)"
#endif
#if USE_SORTER_ENGINE
#define DEFAULT_H0_MM 89.0       // Mat bang tai thuc te ~88-92mm (dung neu luc boot bi vat che ToF)
#define DETECT_DELTA_MM 6.5      // Nguong phat hien vat thap hon mat bang (mm), ket hop loc Median-3 + 2 mau lien tiep
#define CLEAR_DELTA_MM 3.0       // Tre hysteresis mo khoa WaitClear (mm), giu lien mach phoi thap (S)
#define THRESHOLD_SM_MM 7.0      // Nguong T_SM (<=7mm: S, >7mm: M)
#define THRESHOLD_ML_MM 20.0     // Nguong T_ML (>20mm: L)
#define L_HEIGHT_MIN_MM 28.0     // L that 40mm, ToF do ~33 (thap ~7mm). h>=28 la L (Tram 1)
#define L_HEIGHT_MAX_MM 100.0    // Chieu cao toi da size L (Tram 1)
#define M_HEIGHT_MIN_MM 18.0     // M that 30mm, ToF do ~22. 18<=h<28 la M di thang; S do ~13-17 (Tram 2 day S)
#define M_HEIGHT_MAX_MM 28.0     // L duoc xet truoc nen h>=28 la L
#define MIN_VALID_SAMPLES 5      // Toi thieu 5 mau hop le (~125ms @ 40Hz / 25ms budget, loc nhieu bang trong)
#define S_HEIGHT_MIN_MM 5.0      // S: [5, M_HEIGHT_MIN_MM), can hieu chuan tren may
#define SOLENOID_MAX_ON_MS 600   // Chan tren thoi gian hut solenoid (ms)
#define SOLENOID_MIN_OFF_MS 120  // Thoi gian hoi toi thieu giua hai nhip gat (ms)
#define SOLENOID_RATED_DUTY 0.25 // Gioi han nhiet trong cua so 60s
#define BELT_TOF_DISTANCE_MM 290.0 // Khoang cach giua hai tam cam bien ToF 1 va ToF 2 (29 cm)
#endif

// ======================= KIEU DU LIEU =======================
enum StationMode
{
    MODE_PULSE, // Kich Solenoid trong on_time_ms roi nha
    MODE_HOLD   // Kich Solenoid giu cho den khi vat di qua
};

enum StationState
{
    ST_IDLE,      // Cho vat
    ST_ACTIVE,    // Solenoid dang hut
    ST_WAIT_CLEAR // Cho vat roi khoi vung do truoc khi nhan vat tiep theo
};

struct Station
{
    // --- Cau hinh tram ---
    const char *name;
    i2c_inst_t *i2c;
    uint sda_pin, scl_pin, sol_pin;
    StationMode mode;
    uint16_t min_mm, max_mm;  // Khoang cach nhan size, bao gom hai dau mut (mm)
    uint32_t travel_delay_ms; // Thoi gian vat chay tu cam bien -> tay gat (0 = gat ngay)
    uint32_t on_time_ms;      // Thoi gian Solenoid hut (ms)

    // --- Trang thai runtime ---
    VL53L1X *tof;
    bool sensor_ok;
    bool sensor_initialized;
    bool has_valid_target;
    uint16_t distance_mm;
    uint32_t last_data_ms;
    uint32_t last_retry_ms;
    uint32_t last_poll_ms;
    uint32_t last_recover_ms;
    uint8_t init_fail_count;
    uint8_t hit_count;
    uint8_t clear_count;
    StationState state;
    uint32_t state_start_ms;
    uint32_t total_count;

    // --- Hang doi tre di chuyen (FIFO queue) ---
    uint32_t queue_trigger_time[QUEUE_SIZE];
    uint8_t q_head;
    uint8_t q_tail;
    uint8_t q_count;
    uint32_t push_count;
#if USE_SORTER_ENGINE
    sorter_core::StationConfig detector_cfg{};
    sorter_core::TriggerGeometry geometry{};
    sorter_core::ItemDetector detector{sorter_core::StationConfig{}};
    sorter_core::SolenoidActuator actuator{};
    uint32_t measurement_ticket = 0;
    uint32_t missed_count = 0;
    bool manual_test_active = false;
    bool manual_test_pending = false;
    uint32_t manual_test_ready_ms = 0;
    bool servo = false;
    Station1TrialGate servo_gate{};
    uint position_pin = 0;
    uint16_t servo_home_us = SERVO1_HOME_US;
    uint16_t servo_push_us = SERVO1_PUSH_US;
    uint16_t servo_us = 0;
    bool position_last_raw = false;
    uint16_t raw_mm = 0;      // chan doan: mau ToF tho cuoi cung
    uint8_t raw_status = 255; // chan doan: range_status cuoi cung
    uint32_t bad_samples = 0; // chan doan: so mau khong hop le
    uint16_t tof_raw_ring[3]{};
    bool tof_raw_valid_ring[3]{};
    uint8_t tof_ring_idx = 0;
    uint8_t tof_ring_count = 0;
    uint32_t position_log_ms = 0;
    uint32_t calib_seq = 0;
    bool manual_h0 = false;
    bool web_calib_active = false;
    uint32_t web_calib_start_ms = 0;
    std::size_t web_calib_count = 0;
    double web_calib_samples[30]{};
    pegatron_command web_calib_cmd{};
#endif
};

// Web dashboard can pause sorting (belt keeps being measured, solenoids stay off).
static bool sorting_enabled = false;
#if USE_SORTER_ENGINE
static sorter_core::SystemFsm system_fsm;
static uint32_t tray_m_count = 0;
static uint32_t station_min_off_ms = SOLENOID_MIN_OFF_MS;
static bool core1_network_started = false;
static sorter_core::BeltSpeedEstimator belt_speed(sorter_core::BeltSpeedConfig{BELT_TOF_DISTANCE_MM});
#endif

static VL53L1X tof1(TOF1_I2C);
static VL53L1X tof2(TOF2_I2C);

// Tram 1 day L; tram 2 day S; M di thang.
static Station stations[2] = {
    {"TRAM1", TOF1_I2C, TOF1_SDA_PIN, TOF1_SCL_PIN, SOL1_PIN, MODE_PULSE, 0, 62, 0, SERVO_PUSH_MS, &tof1},
    {"TRAM2", TOF2_I2C, TOF2_SDA_PIN, TOF2_SCL_PIN, SOL2_PIN, MODE_PULSE, 62, 75, 0, SERVO_PUSH_MS, &tof2},
};

// ======================= TIEN ICH =======================
static inline uint32_t millis()
{
    return to_ms_since_boot(get_absolute_time());
}

#if !USE_SORTER_ENGINE
static void queuePush(Station &s, uint32_t trigger_at)
{
    if (s.q_count < QUEUE_SIZE)
    {
        s.queue_trigger_time[s.q_tail] = trigger_at;
        s.q_tail = (s.q_tail + 1) % QUEUE_SIZE;
        s.q_count++;
    }
}

static bool queuePop(Station &s, uint32_t *trigger_at)
{
    if (s.q_count == 0)
        return false;
    *trigger_at = s.queue_trigger_time[s.q_head];
    s.q_head = (s.q_head + 1) % QUEUE_SIZE;
    s.q_count--;
    return true;
}

static bool queuePeek(const Station &s, uint32_t *trigger_at)
{
    if (s.q_count == 0)
        return false;
    *trigger_at = s.queue_trigger_time[s.q_head];
    return true;
}
#endif

// =====================================================================
//                       HAM DIEU KHIEN SOLENOID
// =====================================================================
static void solenoidInit(uint pin)
{
    gpio_init(pin);
    gpio_set_dir(pin, GPIO_OUT);
    gpio_put(pin, 0);
}

static void solenoidSet(Station &s, bool on)
{
    gpio_put(s.sol_pin, on ? 1 : 0);
    if (on)
        ++s.push_count;
    printf("[%s] Solenoid (GP%u) -> %s | d=%u mm | Tong: %lu\n",
           s.name, s.sol_pin, on ? "HUT (ON)" : "NHA (OFF)", s.distance_mm, (unsigned long)s.total_count);
}

// ---------------------- Servo + LM393 (moi tram mot gate rieng) ----------------------
static inline bool servoUsesDetach(const Station &)
{
    return true; // Ca 2 tram: ngat xung giu sau khi thu ve goc (chong rung & nong SG90)
}

static void servoWrite(Station &s, uint16_t us)
{
    if (us < SERVO_MIN_US)
        us = SERVO_MIN_US;
    if (us > SERVO_MAX_US)
        us = SERVO_MAX_US;
    if (us == s.servo_us)
        return;
    pwm_set_gpio_level(s.sol_pin, us); // 1 MHz counter: level = pulse width in us
    s.servo_us = us;
}

static void servoDetach(Station &s)
{
    if (s.servo_us == 0)
        return;
    pwm_set_gpio_level(s.sol_pin, 0); // 0% duty = ngat xung giu (giong myServo.detach())
    s.servo_us = 0;
}

static void servoApplyStage(Station &s)
{
    const auto st = s.servo_gate.stage;
    if (st == TrialStage::Extended)
    {
        servoWrite(s, s.servo_push_us);
    }
    else if (st == TrialStage::Recovery)
    {
        servoWrite(s, s.servo_home_us);
    }
    else if (servoUsesDetach(s))
    {
        servoDetach(s);
    }
    else
    {
        servoWrite(s, s.servo_home_us);
    }
}

static void servoInit(Station &s)
{
    gpio_set_function(s.sol_pin, GPIO_FUNC_PWM);
    const uint slice = pwm_gpio_to_slice_num(s.sol_pin);
    static bool pwm_ready = false; // GP10/GP11 chung slice: khong reset servo da khoi tao.
    if (!pwm_ready)
    {
        pwm_config config = pwm_get_default_config();
        pwm_config_set_clkdiv(&config, static_cast<float>(clock_get_hz(clk_sys)) / 1000000.0f);
        pwm_config_set_wrap(&config, 19999); // 20 ms period (50 Hz)
        pwm_init(slice, &config, false);
        pwm_ready = true;
    }
    pwm_set_gpio_level(s.sol_pin, s.servo_home_us);
    pwm_set_enabled(slice, true);
    s.servo_us = s.servo_home_us;
    if (servoUsesDetach(s))
    {
        // Buoc 1 khoi dong: dua thanh day ve sat goc (600us), doi 250ms roi ngat xung giu
        sleep_ms(SERVO_INIT_MS);
        servoDetach(s);
    }
    s.servo_gate = Station1TrialGate{};
    s.servo_gate.position_stable_ms = LM393_STABLE_MS;
    s.servo_gate.wait_limit_ms = LM393_WAIT_LIMIT_MS;
    s.servo_gate.push_ms = s.on_time_ms;
    s.servo_gate.recover_ms = SERVO_RECOVER_MS;
    s.servo_gate.clear_ms = LM393_CLEAR_MS;
    gpio_init(s.position_pin);
    gpio_set_dir(s.position_pin, GPIO_IN);
    gpio_pull_up(s.position_pin);
    s.position_last_raw = gpio_get(s.position_pin);
}

static bool lm393Raw(const Station &s) { return gpio_get(s.position_pin); }
static bool lm393Active(const Station &s) { return lm393Raw(s) == (LM393_ACTIVE_LOW ? false : true); }

// Back to HOME and forget any pending item (pause, fault, E-stop, calib, sensor loss).
static void servoAbort(Station &s)
{
    const bool was_active = (s.servo_us != 0);
    s.servo_gate.reset();
    s.measurement_ticket = 0;
    if (servoUsesDetach(s))
    {
        if (was_active)
        {
            if (RELAY_ACTIVE_LEVEL >= 0 && gpio_get_out_level(RELAY_PIN) != RELAY_ACTIVE_LEVEL)
            {
                // Nguon servo da bi cat boi STOP/E-STOP: ngat xung ngay khong can cho 300ms
                servoDetach(s);
            }
            else
            {
                servoWrite(s, s.servo_home_us);
                sleep_ms(SERVO_RECOVER_MS);
                servoDetach(s);
            }
        }
    }
    else
    {
        servoWrite(s, s.servo_home_us);
    }
}

static const char *sizeName(sorter_core::Size sz);

static void servoQueuePush(Station &s, bool push, uint32_t origin_ms, uint32_t now)
{
    auto &g = s.servo_gate;
    if (g.q_count == Station1TrialGate::QUEUE_MAX)
    {
        g.q_head = (g.q_head + 1) % Station1TrialGate::QUEUE_MAX;
        --g.q_count;
        printf("[%s] Hang doi day -> bo ve cu nhat\n", s.name);
    }
    const std::size_t idx = (g.q_head + g.q_count) % Station1TrialGate::QUEUE_MAX;
    g.q_push[idx] = push;
    g.q_ready[idx] = true;
    g.q_time[idx] = now;
    g.q_origin[idx] = origin_ms;
    ++g.q_count;
}

static void stationTravelWindowMs(uint32_t &out_min_ms, uint32_t &out_wait_ms)
{
    const auto bs = belt_speed.snapshot(true);
    if (bs.last_known && bs.last_mm_s >= 25.0)
    {
        const double exp_ms = (bs.effective_lm_mm / bs.last_mm_s) * 1000.0;
        double min_ms = exp_ms * 0.55;
        if (min_ms < 400.0)
            min_ms = 400.0;
        if (min_ms > 1200.0)
            min_ms = 1200.0;
        double wait_ms = exp_ms * 2.4;
        if (wait_ms < 2400.0)
            wait_ms = 2400.0;
        if (wait_ms > 4000.0)
            wait_ms = 4000.0;
        out_min_ms = static_cast<uint32_t>(min_ms);
        out_wait_ms = static_cast<uint32_t>(wait_ms);
        return;
    }
    out_min_ms = 500u;
    out_wait_ms = 3200u;
}

static inline bool beltSpeedRunning()
{
    return system_fsm.state() == sorter_core::SystemState::Running &&
           stations[0].sensor_ok && stations[1].sensor_ok;
}

static inline int32_t toTenths(double value)
{
    return static_cast<int32_t>(value >= 0.0 ? (value * 10.0 + 0.5) : (value * 10.0 - 0.5));
}

static void recordBeltSpeedMeasurement(const Station &s, const sorter_core::DetectionResult &r, uint32_t now)
{
    if (system_fsm.state() != sorter_core::SystemState::Running)
        return;
    const bool valid = (r.status == sorter_core::MeasurementStatus::Valid);
    if (s.detector_cfg.station == 1)
    {
        belt_speed.on_tof1_ready(r.t0_ms, now, valid, r.action == sorter_core::Action::Pass, r.height_mm);
    }
    else if (s.detector_cfg.station == 2 && belt_speed.on_tof2_ready(r.t0_ms, now, valid, r.height_mm))
    {
        const auto bs = belt_speed.snapshot(true);
        printf("[SPEED] Chuan 2 ToF (290mm): %.1f mm/s (%.2f cm/s) | d_eff LM393=%.1f mm\n",
               bs.speed_mm_s, bs.speed_mm_s / 10.0, bs.effective_lm_mm);
    }
}

static void servoStep(Station &s, uint32_t now, bool enabled)
{
    const bool raw = lm393Raw(s);
    const bool active = lm393Active(s);
    if (raw != s.position_last_raw)
    {
        s.position_last_raw = raw;
        if (s.position_log_ms == 0 || static_cast<uint32_t>(now - s.position_log_ms) >= 20u)
        {
            s.position_log_ms = now;
            printf("[%s LM393] DO=%u -> %s (t=%lu ms, Q=%u, RL26=%u)\n", s.name, (unsigned)raw,
                   active ? "CO VAT" : "KHONG VAT", (unsigned long)now,
                   (unsigned)s.servo_gate.q_count, (unsigned)gpio_get_out_level(RELAY_PIN));
        }
    }

    auto &g = s.servo_gate;
    if (!enabled)
    {
        g.reset();
        g.need_release = active; // Neu LM393 dang dinh san luc bat, cho nha ve trong
        servoApplyStage(s);
        return;
    }

    // 1. Chu ky servo: Extended (PUSH) -> Recovery (HOME) -> Idle (DETACH cho ca 2 tram)
    if (g.stage == TrialStage::Extended && now - g.stage_since >= g.push_ms)
    {
        g.stage = TrialStage::Recovery;
        g.stage_since = now;
        printf(">>> [%s] SERVO GP%u THU VE GOC: PWM=%u us trong %lu ms\n",
               s.name, (unsigned)s.sol_pin, (unsigned)s.servo_home_us, (unsigned long)g.recover_ms);
    }
    else if (g.stage == TrialStage::Recovery && now - g.stage_since >= g.recover_ms)
    {
        g.stage = TrialStage::Idle;
        printf(">>> [%s] SERVO GP%u DAY THANH CONG -> NGAT XUNG GIU (PWM=0 us, DETACH) | Tong da day: %lu\n",
               s.name, (unsigned)s.sol_pin, (unsigned long)s.push_count);
    }

    // 2. Tu bo ve qua han (khong khoa tram)
    uint32_t min_travel_ms = 500u;
    uint32_t wait_limit_ms = 3200u;
    stationTravelWindowMs(min_travel_ms, wait_limit_ms);
    g.min_travel_ms = min_travel_ms;
    g.wait_limit_ms = wait_limit_ms;
    while (g.q_count > 0 && now - g.q_time[g.q_head] >= g.wait_limit_ms)
    {
        g.q_head = (g.q_head + 1) % Station1TrialGate::QUEUE_MAX;
        --g.q_count;
        printf("[%s] Bo ve qua han >%lums (con %u ve)\n",
               s.name, (unsigned long)g.wait_limit_ms, (unsigned)g.q_count);
    }

    // 3. Cho LM393 nha ve trong VA servo da thu xong ve IDLE truoc khi nhan phoi tiep theo
    // (tranh canh servo thu ve luot qua LM393 cuop mat ve cua hop ke tiep)
    if (g.need_release)
    {
        if (active || g.stage != TrialStage::Idle)
        {
            g.release_timing = false;
        }
        else
        {
            if (!g.release_timing)
            {
                g.release_timing = true;
                g.release_since = now;
            }
            if (now - g.release_since >= g.clear_ms)
                g.need_release = false;
        }
        servoApplyStage(s);
        return;
    }

    // 4. Canh len LM393 (TRONG -> CO VAT, on dinh >= position_stable_ms)
    if (!active)
    {
        g.position_timing = false;
    }
    else
    {
        if (!g.position_timing)
        {
            g.position_timing = true;
            g.position_since = now;
        }
        if (now - g.position_since >= g.position_stable_ms)
        {
            g.position_timing = false;
            g.need_release = true;
            g.release_timing = false;
            // Khong goi finish_early() tai LM393 vi ToF cach LM393 ~9.7cm:
            // hop dang o LM393 khong the la hop dang do o ToF phia sau.
            if (g.q_count == 0)
            {
                printf(">>> [%s] LM393 THAY VAT -> KHONG DAY (hang doi rong)\n", s.name);
            }
            else if (static_cast<uint32_t>(g.position_since - g.q_origin[g.q_head]) < min_travel_ms)
            {
                const uint32_t age_ms = static_cast<uint32_t>(g.position_since - g.q_origin[g.q_head]);
                printf(">>> [%s] LM393 THAY VAT -> KHONG DAY (ve dau moi qua ToF %lu ms < %lu ms -> giu lai, con %u ve)\n",
                       s.name, (unsigned long)age_ms, (unsigned long)min_travel_ms, (unsigned)g.q_count);
            }
            else
            {
                if (s.detector_cfg.station == 1 && system_fsm.state() == sorter_core::SystemState::Running &&
                    belt_speed.on_lm393_1_trigger(g.position_since))
                {
                    const auto bs = belt_speed.snapshot(true);
                    printf("[SPEED] ToF1->LM393: %.1f mm/s (%.2f cm/s) | d_eff=%.1f mm%s\n",
                           bs.speed_mm_s, bs.speed_mm_s / 10.0, bs.effective_lm_mm,
                           bs.calibrated ? "" : " [tam tinh]");
                }
                const bool push = g.q_push[g.q_head];
                g.q_head = (g.q_head + 1) % Station1TrialGate::QUEUE_MAX;
                --g.q_count;
                if (!push)
                {
                    printf(">>> [%s] LM393 THAY VAT -> KHONG DAY (CHO QUA) | hang doi con %u ve\n",
                           s.name, (unsigned)g.q_count);
                }
                else if (g.stage != TrialStage::Idle)
                {
                    printf(">>> [%s] LM393 THAY VAT -> KHONG DAY (SERVO GP%u DANG BAN)\n",
                           s.name, (unsigned)s.sol_pin);
                }
                else
                {
                    g.stage = TrialStage::Extended;
                    g.stage_since = now;
                    ++s.push_count;
                    printf(">>> [%s] LM393 THAY VAT -> KICH SERVO GP%u DAY RA: PWM=%u us trong %lu ms (lan #%lu, RL26=%u)\n",
                           s.name, (unsigned)s.sol_pin, (unsigned)s.servo_push_us,
                           (unsigned long)g.push_ms, (unsigned long)s.push_count,
                           (unsigned)gpio_get_out_level(RELAY_PIN));
                }
            }
        }
    }

    servoApplyStage(s);
}

static bool anyManualTestActive()
{
    return stations[0].manual_test_active || stations[1].manual_test_active;
}

// Stop whatever the station is doing (solenoid release or servo home).
static void stationRelease(Station &s, uint32_t now)
{
    s.manual_test_pending = false;
    s.manual_test_active = false;
    if (s.servo)
    {
        servoAbort(s);
        return;
    }
    const auto off_tick = s.actuator.tick(now, false);
    if (off_tick.changed)
        solenoidSet(s, false);
}

#if USE_SORTER_ENGINE
static const char *fsmStateName(sorter_core::SystemState st);
static void answerCommand(const pegatron_command &command, const char *reason);
static void saveStationConfigToFlash();

static inline bool estopTriggered() { return control_panel::estopTriggered(); }
static inline bool stopOpen() { return control_panel::stopOpen(); }
static inline void relayUpdate() { control_panel::syncRelay(system_fsm, anyManualTestActive()); }
static inline const char *controlBlockReason() { return control_panel::blockReason(system_fsm); }

static void syncStationRawBounds(Station &s)
{
    const double h0 = s.detector_cfg.h0_mm;
    if (s.detector_cfg.station == 1)
    {
        s.min_mm = h0 > s.detector_cfg.l_max_mm ? static_cast<uint16_t>(h0 - s.detector_cfg.l_max_mm) : 0;
        s.max_mm = h0 > s.detector_cfg.l_min_mm ? static_cast<uint16_t>(h0 - s.detector_cfg.l_min_mm) : 0;
    }
    else
    {
        s.min_mm = h0 > s.detector_cfg.m_min_mm ? static_cast<uint16_t>(h0 - s.detector_cfg.m_min_mm) : 0;
        s.max_mm = h0 > s.detector_cfg.s_min_mm ? static_cast<uint16_t>(h0 - s.detector_cfg.s_min_mm) : 0;
    }
}

static void abortWebCalib(Station &s, const char *reason)
{
    if (!s.web_calib_active)
        return;
    s.web_calib_active = false;
    s.web_calib_count = 0;
    printf("[%s] WEB CALIB HUY: %s\n", s.name, reason ? reason : "UNKNOWN");
    answerCommand(s.web_calib_cmd, reason);
}

static void pollControls()
{
    control_panel::update(system_fsm, sorting_enabled, [](uint32_t now)
                          {
        const char *stop_reason = controlBlockReason() ? controlBlockReason() : "STOP_ACTIVE";
        for (Station &s : stations) {
            stationRelease(s, now);
            abortWebCalib(s, stop_reason);
            s.detector.reset();
            s.state = ST_IDLE;
        } }, anyManualTestActive());
    if (system_fsm.state() != sorter_core::SystemState::Idle)
    {
        for (Station &s : stations)
            abortWebCalib(s, "LOCAL_OVERRIDE");
    }
}
#endif

static bool stationActive(const Station &s)
{
    return s.servo ? (s.manual_test_pending || s.servo_gate.stage == TrialStage::Extended) : s.actuator.is_on();
}

static bool startServoManualPush(Station &s, uint32_t now)
{
    if (!s.servo_gate.force_push(now))
        return false;
    s.manual_test_active = true;
    ++s.push_count;
    servoWrite(s, s.servo_push_us);
    printf("[%s] TEST: servo GP%u day (%u us) | RL26=%u\n",
           s.name, (unsigned)s.sol_pin, (unsigned)s.servo_push_us,
           (unsigned)gpio_get_out_level(RELAY_PIN));
    return true;
}

// Bench push. Caller has already checked FSM is safe and sensor_ok.
static void stationManualTest(Station &s, uint32_t now)
{
    if (s.servo)
    {
        if (s.manual_test_pending || s.servo_gate.stage != TrialStage::Idle)
            return;
        if (RELAY_ACTIVE_LEVEL >= 0 && gpio_get_out_level(RELAY_PIN) != RELAY_ACTIVE_LEVEL)
        {
            // Relay MY4 dang ngat nguon Buck 2 (5V servo): dong RL26 truoc va cho 5V on dinh.
            s.manual_test_active = true;
            s.manual_test_pending = true;
            s.manual_test_ready_ms = now + SERVO_MANUAL_POWER_PRECHARGE_MS;
            relayUpdate();
            s.state = ST_ACTIVE;
            printf("[%s] TEST: dong RL26 cap nguon servo, cho %u ms...\n",
                   s.name, (unsigned)SERVO_MANUAL_POWER_PRECHARGE_MS);
            return;
        }
        startServoManualPush(s, now);
    }
    else if (s.actuator.trigger_manual(now, s.on_time_ms))
    {
        s.manual_test_active = true;
        const auto on_tick = s.actuator.tick(now, true);
        if (on_tick.changed && on_tick.solenoid_on)
            solenoidSet(s, true);
    }
    s.state = stationActive(s) ? ST_ACTIVE : ST_IDLE;
}

// =====================================================================
//                       HAM CAM BIEN ToF (VL53L1X)
// =====================================================================
static void i2cBusRecover(uint sda_pin, uint scl_pin)
{
    gpio_init(sda_pin);
    gpio_set_dir(sda_pin, GPIO_IN);
    gpio_pull_up(sda_pin);

    gpio_init(scl_pin);
    gpio_set_dir(scl_pin, GPIO_OUT);
    gpio_put(scl_pin, 1);
    sleep_us(5);

    if (!gpio_get(sda_pin))
    {
        for (int pulse = 0; pulse < 9 && !gpio_get(sda_pin); ++pulse)
        {
            gpio_put(scl_pin, 0);
            sleep_us(5);
            gpio_put(scl_pin, 1);
            sleep_us(5);
        }
        // Phat STOP condition de nha slave bi treo sau soft reset.
        gpio_set_dir(sda_pin, GPIO_OUT);
        gpio_put(sda_pin, 0);
        sleep_us(5);
        gpio_put(scl_pin, 1);
        sleep_us(5);
        gpio_set_dir(sda_pin, GPIO_IN);
        gpio_pull_up(sda_pin);
        sleep_us(5);
    }
}

static void i2cBusInit(Station &s)
{
    i2cBusRecover(s.sda_pin, s.scl_pin);
    i2c_init(s.i2c, I2C_BAUDRATE);
    gpio_set_function(s.sda_pin, GPIO_FUNC_I2C);
    gpio_set_function(s.scl_pin, GPIO_FUNC_I2C);
    gpio_pull_up(s.sda_pin);
    gpio_pull_up(s.scl_pin);
}

static bool tofInit(Station &s)
{
    const uint32_t t_enter = millis();
    s.last_retry_ms = t_enter;
    // Reset cung: keo LPN/XSHUT xuong 0V roi nha (input + pull-up, an toan ca khi module tu keo len VIN).
    const uint xshut = (s.i2c == i2c0) ? TOF1_XSHUT_PIN : TOF2_XSHUT_PIN;
    gpio_init(xshut);
    gpio_put(xshut, 0);
    gpio_set_dir(xshut, GPIO_OUT);
    sleep_ms(10);
    gpio_set_dir(xshut, GPIO_IN);
    gpio_pull_up(xshut);
    sleep_ms(5); // VL53L1X boot ~1.2 ms (tBOOT), du phong
    i2cBusInit(s);
    sleep_us(10);
    const unsigned sda_idle = gpio_get(s.sda_pin);
    const unsigned scl_idle = gpio_get(s.scl_pin);
    s.sensor_initialized = s.tof->init(true);
    if (!s.sensor_initialized)
    {
        printf("[%s] LOI: Khong khoi tao duoc VL53L1X tren %s (mat %lu ms)\n",
               s.name, s.i2c == i2c0 ? "I2C0" : "I2C1", (unsigned long)(millis() - t_enter));
        const auto &diag = s.tof->initDiagnostic();
        printf("[%s] TOF_DIAG stage=%s model=0x%04X boot=0x%02X SDA_IDLE=%u SCL_IDLE=%u",
               s.name, diag.stage, (unsigned)diag.model_id, (unsigned)diag.boot_status, sda_idle, scl_idle);
        if (diag.i2c_operation)
        {
            const char *reason = "SHORT_TRANSFER";
            if (diag.i2c_result == PICO_ERROR_GENERIC)
                reason = "NO_ACK_OR_BUS_ERROR";
            else if (diag.i2c_result == PICO_ERROR_TIMEOUT)
                reason = "I2C_TIMEOUT";
            printf(" i2c=%s op=%s reg=0x%04X rc=%d",
                   reason, diag.i2c_operation, (unsigned)diag.i2c_register, diag.i2c_result);
        }
        printf("\n");
        if (s.init_fail_count < 255)
            ++s.init_fail_count;
        s.sensor_ok = false;
        return false;
    }
    s.tof->setDistanceMode(VL53L1X::Medium);  // Che do tam trung (chinh xac cho bang tai)
    s.tof->setMeasurementTimingBudget(25000); // 25ms integration (~40Hz): giam nhieu photon cho bang tai ~7cm/s
    s.tof->startContinuous(25);
    if (s.tof->lastI2cError())
    {
        if (s.init_fail_count < 255)
            ++s.init_fail_count;
        s.sensor_ok = false;
        return false;
    }
    s.init_fail_count = 0;
    s.sensor_ok = true;
    s.has_valid_target = false;
    s.hit_count = 0;
    s.clear_count = 0;
    s.tof_ring_idx = 0;
    s.tof_ring_count = 0;
    s.last_data_ms = millis();
    s.last_poll_ms = s.last_data_ms;
    s.last_recover_ms = s.last_data_ms;
    printf("[%s] VL53L1X khoi tao THANH CONG!\n", s.name);
    return true;
}

static bool tofRead(Station &s)
{
    if (!s.sensor_ok)
        return false;

    const uint32_t now = millis();
    if (now - s.last_poll_ms < 3)
        return false; // Nhip doc 3ms (>300 Hz cho timing budget 15ms) giam tai I2C va EMI
    s.last_poll_ms = now;

    if (s.tof->dataReady())
    {
        uint16_t d = s.tof->read(false);
        if (s.tof->lastI2cError())
        {
            ++s.bad_samples;
            return false;
        }
        uint8_t status = s.tof->ranging_data.range_status;
        const bool raw_valid = (status == 0 && d > 0 && d < MAX_VALID_RANGE_MM);
        s.raw_mm = d;
        s.raw_status = status;
        if (!raw_valid)
            ++s.bad_samples;

        // Loc trung vi truot 3 mau (Median-3) loai gai nhieu +-4..5mm truoc khi do va gui Dashboard
        s.tof_raw_ring[s.tof_ring_idx] = d;
        s.tof_raw_valid_ring[s.tof_ring_idx] = raw_valid;
        s.tof_ring_idx = static_cast<uint8_t>((s.tof_ring_idx + 1u) % 3u);
        if (s.tof_ring_count < 3u)
            ++s.tof_ring_count;

        if (s.tof_ring_count < 3u)
        {
            s.distance_mm = raw_valid ? d : MAX_VALID_RANGE_MM;
            s.has_valid_target = raw_valid;
        }
        else
        {
            uint16_t vals[3]{};
            uint8_t n_valid = 0;
            for (uint8_t k = 0; k < 3u; ++k)
            {
                if (s.tof_raw_valid_ring[k])
                    vals[n_valid++] = s.tof_raw_ring[k];
            }
            if (n_valid == 3u)
            {
                uint16_t a = vals[0], b = vals[1], c = vals[2];
                if (a > b) { const uint16_t t = a; a = b; b = t; }
                if (b > c) { const uint16_t t = b; b = c; c = t; }
                if (a > b) { const uint16_t t = a; a = b; b = t; }
                s.distance_mm = b;
                s.has_valid_target = true;
            }
            else if (n_valid == 2u)
            {
                s.distance_mm = static_cast<uint16_t>((vals[0] + vals[1] + 1u) / 2u);
                s.has_valid_target = true;
            }
            else
            {
                s.distance_mm = MAX_VALID_RANGE_MM;
                s.has_valid_target = false;
            }
        }

        s.last_data_ms = now;
        return true;
    }

    if (now - s.last_data_ms >= SENSOR_RECOVER_MS && now - s.last_recover_ms >= SENSOR_RECOVER_MS)
    {
        s.last_recover_ms = now;
        i2cBusInit(s);
        s.tof->recoverInterrupt();
    }

    if (now - s.last_data_ms > SENSOR_TIMEOUT_MS)
    {
        printf("[%s] LOI: Mat tin hieu cam bien!\n", s.name);
        s.sensor_ok = false;
    }
    return false;
}

// =====================================================================
//                       LOGIC MOI TRAM (STATE MACHINE)
// =====================================================================
#if USE_SORTER_ENGINE
static const char *sizeName(sorter_core::Size sz)
{
    switch (sz)
    {
    case sorter_core::Size::S:
        return "S";
    case sorter_core::Size::M:
        return "M";
    case sorter_core::Size::L:
        return "L";
    default:
        return "?";
    }
}

static bool stepWebCalib(Station &s, uint32_t now)
{
    if (!s.web_calib_active)
        return false;
    if (system_fsm.state() != sorter_core::SystemState::Idle)
    {
        abortWebCalib(s, "LOCAL_OVERRIDE");
        return true;
    }
    if (tofRead(s) && s.raw_status == 0 && s.raw_mm > 0 && s.raw_mm < MAX_VALID_RANGE_MM && s.web_calib_count < 30)
    {
        s.web_calib_samples[s.web_calib_count++] = static_cast<double>(s.raw_mm);
    }
    if (s.web_calib_count < 30 && static_cast<uint32_t>(now - s.web_calib_start_ms) < 1800u)
        return true;

    if (s.web_calib_count < 15)
    {
        printf("[%s] WEB CALIB TU CHOI: thieu mau (%u/30)\n", s.name, (unsigned)s.web_calib_count);
        abortWebCalib(s, "TOO_FEW_SAMPLES");
        return true;
    }

    const auto res = sorter_core::compute_c1_baseline(s.web_calib_samples, s.web_calib_count, 3.0);
    if (!sorter_core::is_finite(res.h0_mm) || res.h0_mm < 75.0 || res.h0_mm > 120.0)
    {
        printf("[%s] WEB CALIB TU CHOI: H0=%.1fmm ngoai [75,120]mm (co vat che ToF?)\n",
               s.name, res.h0_mm);
        abortWebCalib(s, "REFERENCE_OUT_OF_RANGE");
        return true;
    }
    if (!res.ok)
    {
        printf("[%s] WEB CALIB TU CHOI: mat bang chua on dinh (H0=%.1fmm, sigma=%.2fmm > 3.0mm)\n",
               s.name, res.h0_mm, res.sigma_mm);
        abortWebCalib(s, "UNSTABLE_SURFACE");
        return true;
    }

    s.detector_cfg.h0_mm = res.h0_mm;
    s.detector.set_config(s.detector_cfg);
    s.detector.reset();
    syncStationRawBounds(s);
    s.manual_h0 = false;
    ++s.calib_seq;
    s.web_calib_active = false;
    s.web_calib_count = 0;
    printf("[%s] WEB CALIB THANH CONG (%u mau): H0=%.1fmm, sigma0=%.2fmm\n",
           s.name, (unsigned)res.valid_count, res.h0_mm, res.sigma_mm);
    saveStationConfigToFlash();
    answerCommand(s.web_calib_cmd, nullptr);
    return true;
}

static void stationUpdate(Station &s)
{
    const uint32_t now = millis();

    // 1. Kiem tra ket noi cam bien
    if (!s.sensor_ok)
    {
        abortWebCalib(s, "TOF_UNAVAILABLE");
        if (s.detector.state() == sorter_core::ItemDetector::State::Collecting)
        {
            const auto rescued = s.detector.finish_early();
            if (rescued.ready && system_fsm.state() == sorter_core::SystemState::Running &&
                (rescued.action == sorter_core::Action::Push || rescued.action == sorter_core::Action::Pass))
            {
                const bool push = rescued.action == sorter_core::Action::Push;
                recordBeltSpeedMeasurement(s, rescued, now);
                printf(">>> [%s] CUU VE TRUOC MAT TOF: mau=%u | h=%.1f mm => SIZE %s -> %s\n",
                       s.name, (unsigned)rescued.total_samples, rescued.height_mm, sizeName(rescued.size),
                       push ? "DAY (PUSH)" : "CHO QUA (PASS)");
                if (s.servo)
                    servoQueuePush(s, push, rescued.t0_ms, now);
                if (push)
                    ++s.total_count;
                if (s.detector_cfg.station == 2 && rescued.size == sorter_core::Size::M)
                    ++tray_m_count;
            }
        }
        s.manual_test_pending = false;
        s.manual_test_active = false;
        if (s.servo)
            servoStep(s, now, system_fsm.state() == sorter_core::SystemState::Running);
        else
            stationRelease(s, now);
        relayUpdate();
        s.measurement_ticket = 0;
        s.detector.reset();
        s.state = ST_IDLE;
        const uint32_t retry_ms = (s.init_fail_count >= 3) ? 1000u : SENSOR_RETRY_MS;
        if (now - s.last_retry_ms > retry_ms)
            tofInit(s);
        return;
    }

    if (stepWebCalib(s, now))
        return;

    // 2. Do chieu cao ToF; chi xep hang doi khi phep do hop le (khong xep nhieu 1 mau)
    if (tofRead(s))
    {
        const double sample_mm = s.has_valid_target ? static_cast<double>(s.distance_mm) : -1.0;
        const auto res = s.detector.feed(sample_mm, now);
        const bool running = system_fsm.state() == sorter_core::SystemState::Running;
        if (res.started)
        {
            if (running && s.detector_cfg.station == 1)
                belt_speed.on_tof1_start(res.t0_ms);
            printf(">>> [%s] PHAT HIEN VAT qua ToF (d=%u mm, H0=%.1f mm)\n",
                   s.name, (unsigned)s.distance_mm, s.detector_cfg.h0_mm);
        }
        if (res.ready)
        {
            recordBeltSpeedMeasurement(s, res, now);
            const char *act_str =
                res.action == sorter_core::Action::Push ? "DAY (PUSH)" : res.action == sorter_core::Action::Missed ? "BO LO (MISSED)"
                                                                     : res.action == sorter_core::Action::Invalid  ? "LOI DO (INVALID)"
                                                                                                                   : "CHO QUA (PASS)";
            printf(">>> [%s] DO XONG: mau=%u (giu %u) | d_med=%.1f mm | CHIEU CAO h=%.1f mm => QUYET DINH: SIZE %s -> %s [st=%u]%s\n",
                   s.name, (unsigned)res.total_samples, (unsigned)res.kept_samples,
                   res.median_distance_mm, res.height_mm, sizeName(res.size),
                   act_str, (unsigned)res.status, running ? "" : " (CHI LOG - CHUA CHAY)");
            if (running)
            {
                const bool valid_decision =
                    res.action == sorter_core::Action::Push || res.action == sorter_core::Action::Pass;
                const bool real_item_pass =
                    (res.action == sorter_core::Action::Missed) ||
                    (res.status == sorter_core::MeasurementStatus::InvalidHeight);
                const bool push = res.action == sorter_core::Action::Push;
                if (s.servo)
                {
                    if (valid_decision || real_item_pass)
                    {
                        servoQueuePush(s, push, res.t0_ms, now);
                        printf(">>> [%s] HANG DOI: da xep lenh [%s] cho LM393 (dang cho: %u ve)\n",
                               s.name, push ? "DAY" : "CHO QUA", (unsigned)s.servo_gate.q_count);
                    }
                }
                else if (push)
                {
                    if (!s.actuator.enqueue(res.t0_ms, sorter_core::compute_trigger_delay_ms(s.geometry)))
                        printf("[%s] CANH BAO: Hang doi hen gio day!\n", s.name);
                }
                if (push)
                    ++s.total_count;
                if (res.action == sorter_core::Action::Missed || res.action == sorter_core::Action::Invalid)
                    ++s.missed_count;
                if (s.detector_cfg.station == 2 && res.size == sorter_core::Size::M)
                    ++tray_m_count;
            }
            s.measurement_ticket = 0;
        }
    }

    // 3. Cap nhat actuator FIFO + chan nhiet duty cycle
    const bool allow_actuation =
        system_fsm.outputs_allowed() ||
        (system_fsm.state() == sorter_core::SystemState::Idle && s.manual_test_active);
    if (s.servo)
    {
        if (s.manual_test_pending)
        {
            if (!allow_actuation)
            {
                stationRelease(s, now);
                relayUpdate();
            }
            else if (static_cast<int32_t>(now - s.manual_test_ready_ms) >= 0)
            {
                s.manual_test_pending = false;
                if (!startServoManualPush(s, now))
                {
                    s.manual_test_active = false;
                    relayUpdate();
                }
            }
        }
        else
        {
            servoStep(s, now, allow_actuation);
            if (s.servo_gate.stage == TrialStage::Idle && s.manual_test_active)
            {
                s.manual_test_active = false;
                relayUpdate();
            }
        }
    }
    else
    {
        const sorter_core::ActuatorTick tick = s.actuator.tick(now, allow_actuation);
        if (tick.changed)
            solenoidSet(s, tick.solenoid_on);
        if (!tick.solenoid_on)
            s.manual_test_active = false;
        if (tick.overheat_fault)
        {
            system_fsm.trigger_fault(sorter_core::FaultCode::Overheat);
            sorting_enabled = false;
            printf("[%s] LOI QUA NHIET SOLENOID (duty=%.0f%%) -> FAULT!\n",
                   s.name, tick.duty_ratio * 100.0);
        }
    }

    // 4. Dong bo trang thai hien thi Serial / Dashboard
    if (stationActive(s))
    {
        s.state = ST_ACTIVE;
    }
    else if (s.detector.state() == sorter_core::ItemDetector::State::WaitClear)
    {
        s.state = ST_WAIT_CLEAR;
    }
    else
    {
        s.state = ST_IDLE;
    }
}
#else
static void stationUpdate(Station &s)
{
    uint32_t now = millis();

    // 1. Kiem tra ket noi cam bien
    if (!s.sensor_ok)
    {
        if (s.state != ST_IDLE)
        {
            solenoidSet(s, false);
            s.state = ST_IDLE;
        }
        const uint32_t retry_ms = (s.init_fail_count >= 3) ? 1000u : SENSOR_RETRY_MS;
        if (now - s.last_retry_ms > retry_ms)
            tofInit(s);
        return;
    }

    // 2. Doc cam bien & loc nhieu (debounce)
    if (tofRead(s))
    {
        bool matches_size = s.has_valid_target &&
                            s.distance_mm >= s.min_mm && s.distance_mm <= s.max_mm;
        if (matches_size)
        {
            if (s.hit_count < 255)
                s.hit_count++;
        }
        else
        {
            s.hit_count = 0;
        }

        // Chi phep nhan phoi moi khi thay mat bang tai, khong dung mau loi de mo khoa.
        if (s.has_valid_target && s.distance_mm >= BELT_CLEAR_MIN_MM)
        {
            if (s.clear_count < 255)
                s.clear_count++;
        }
        else
        {
            s.clear_count = 0;
        }
    }

    bool object_detected = (s.hit_count >= DEBOUNCE_COUNT);
    bool object_cleared = (s.clear_count >= CLEAR_COUNT);

    // 3. Phat hien vat moi -> dua vao hang doi (Queue)
    if (sorting_enabled && s.state == ST_IDLE && object_detected)
    {
        s.total_count++;
        printf("[%s] PHAT HIEN VAT #%lu: d=%u mm (size %u-%u mm)\n",
               s.name, (unsigned long)s.total_count, s.distance_mm, s.min_mm, s.max_mm);

        if (s.travel_delay_ms == 0)
        {
            solenoidSet(s, true);
            s.state = ST_ACTIVE;
            s.state_start_ms = now;
        }
        else
        {
            queuePush(s, now + s.travel_delay_ms);
            printf("[%s] Cho vat chay toi tay gat sau %lu ms...\n", s.name, (unsigned long)s.travel_delay_ms);
            s.state = ST_WAIT_CLEAR;
        }
    }

    // 4. Kiem tra hang doi tre di chuyen
    if (s.state != ST_ACTIVE && s.q_count > 0)
    {
        uint32_t target_time = 0;
        if (queuePeek(s, &target_time) && (int32_t)(now - target_time) >= 0)
        {
            queuePop(s, &target_time);
            solenoidSet(s, true);
            s.state = ST_ACTIVE;
            s.state_start_ms = now;
        }
    }

    // 5. Quan ly thoi gian Solenoid dang hut
    if (s.state == ST_ACTIVE)
    {
        uint32_t elapsed = now - s.state_start_ms;

        if (s.mode == MODE_PULSE)
        {
            if (elapsed >= s.on_time_ms)
            {
                solenoidSet(s, false);
                s.state = ST_WAIT_CLEAR;
            }
        }
        else
        { // MODE_HOLD
            if (object_cleared)
            {
                printf("[%s] Vat da qua tay gat sau %lu ms\n", s.name, (unsigned long)elapsed);
                solenoidSet(s, false);
                s.state = ST_IDLE;
                s.hit_count = 0;
            }
            else if (elapsed >= s.on_time_ms)
            {
                printf("[%s] CANH BAO: Hut qua %lu ms, nha de bao ve cuon day!\n",
                       s.name, (unsigned long)s.on_time_ms);
                solenoidSet(s, false);
                s.state = ST_WAIT_CLEAR;
            }
        }
    }

    // 6. Cho vat roi khoi vung do truoc khi nhan vat tiep theo
    if (s.state == ST_WAIT_CLEAR)
    {
        if (object_cleared)
        {
            s.state = ST_IDLE;
            s.hit_count = 0;
        }
    }
}
#endif

// =====================================================================
//                       DEBUG SERIAL
// =====================================================================
static const char *stateName(StationState st)
{
    switch (st)
    {
    case ST_IDLE:
        return "IDLE";
    case ST_ACTIVE:
        return "ACTIVE";
    case ST_WAIT_CLEAR:
        return "WAIT_CLR";
    }
    return "?";
}

static const char *sensorErrorName(const Station &s)
{
    const auto &diag = s.tof->initDiagnostic();
    if (diag.i2c_operation)
    {
        if (diag.i2c_result == PICO_ERROR_TIMEOUT)
            return "I2C_TIMEOUT";
        if (diag.i2c_result == PICO_ERROR_GENERIC)
            return "NO_ACK_OR_BUS_ERROR";
        return "SHORT_TRANSFER";
    }
    return s.sensor_initialized ? "MAT_DU_LIEU" : "LOI_KHOI_TAO";
}

static void printStatus()
{
    for (int i = 0; i < 2; i++)
    {
        Station &s = stations[i];
        if (!s.sensor_ok)
        {
            printf("%s: %s !          ", s.name, sensorErrorName(s));
        }
        else if (!s.has_valid_target || s.distance_mm >= MAX_VALID_RANGE_MM)
        {
            printf("%s: d= ----mm [%-8s | #%2lu] ", s.name, stateName(s.state), (unsigned long)s.total_count);
        }
        else
        {
            printf("%s: d=%4umm [%-8s | #%2lu] ", s.name, s.distance_mm, stateName(s.state), (unsigned long)s.total_count);
        }
    }
#if USE_SORTER_ENGINE
    printf("| FSM=%-7s G18=%u ST19=%u SP20=%u ES21=%u G22=%u RL26=%u | LM1=%u(%c) LM2=%u(%c) | SV=(%u,%u) Q=(%u,%u)",
           fsmStateName(system_fsm.state()),
           (unsigned)gpio_get(18),
           (unsigned)gpio_get(START_PIN),
           (unsigned)gpio_get(STOP_PIN),
           (unsigned)gpio_get(ESTOP_PIN),
           (unsigned)gpio_get(22),
           RELAY_ACTIVE_LEVEL >= 0 ? (unsigned)gpio_get_out_level(RELAY_PIN) : 0u,
           (unsigned)lm393Raw(stations[0]), lm393Active(stations[0]) ? 'V' : '-',
           (unsigned)lm393Raw(stations[1]), lm393Active(stations[1]) ? 'V' : '-',
           (unsigned)stations[0].servo_us,
           (unsigned)stations[1].servo_us,
           (unsigned)stations[0].servo_gate.q_count,
           (unsigned)stations[1].servo_gate.q_count);
#endif
    printf("\n");
}

// =====================================================================
//                       MAIN
// =====================================================================
// Only core 0 reads the stations or changes an output. Core 1 owns CYW43/lwIP.
static queue_t snapshot_queue, command_queue, ack_queue, config_queue, config_ack_queue;
alignas(32) static uint32_t network_stack[2560];

#if USE_SORTER_ENGINE
static const char *stationActionIdleDeny(const Station &s, bool require_tof)
{
    if (system_fsm.state() == sorter_core::SystemState::Running)
        return "SORTING_ACTIVE";
    if (system_fsm.estop_active() || system_fsm.state() == sorter_core::SystemState::Estop)
        return "ESTOP_ACTIVE";
    if (system_fsm.state() == sorter_core::SystemState::Fault)
        return "FAULT_ACTIVE";
    if (require_tof && !s.sensor_ok)
        return "TOF_UNAVAILABLE";
    return (!s.manual_test_pending && s.state == ST_IDLE && !s.web_calib_active) ? nullptr : "STATION_BUSY";
}
#endif

// One rule set for both the permissions shown on the web and the checks before acting.
static const char *denyReason(pegatron_action action, unsigned station)
{
#if USE_SORTER_ENGINE
    if (action == PEGATRON_ENABLE || action == PEGATRON_TEST ||
        action == PEGATRON_CALIBRATE || action == PEGATRON_SET_REFERENCE)
    {
        if (const char *reason = controlBlockReason())
            return reason;
    }
    switch (action)
    {
    case PEGATRON_ENABLE:
        if (system_fsm.state() == sorter_core::SystemState::Running)
            return "ALREADY_SORTING";
        if (system_fsm.estop_active() || system_fsm.state() == sorter_core::SystemState::Estop)
        {
            return "ESTOP_ACTIVE";
        }
        if (stations[0].web_calib_active || stations[1].web_calib_active)
            return "STATION_BUSY";
        return nullptr;
    case PEGATRON_PAUSE:
        return system_fsm.state() == sorter_core::SystemState::Running ? nullptr : "ALREADY_PAUSED";
    case PEGATRON_TEST:
    case PEGATRON_CALIBRATE:
    case PEGATRON_SET_REFERENCE:
    {
        if (station != 1 && station != 2)
            return "BAD_STATION";
        const Station &s = stations[station - 1];
        return stationActionIdleDeny(s, action != PEGATRON_SET_REFERENCE);
    }
    default:
        return "NOT_SUPPORTED";
    }
#else
    switch (action)
    {
    case PEGATRON_ENABLE:
        return sorting_enabled ? "ALREADY_SORTING" : nullptr;
    case PEGATRON_PAUSE:
        return sorting_enabled ? nullptr : "ALREADY_PAUSED";
    case PEGATRON_TEST:
    {
        const Station &s = stations[station - 1];
        if (sorting_enabled)
            return "SORTING_ACTIVE";
        if (!s.sensor_ok)
            return "TOF_UNAVAILABLE";
        return s.state == ST_IDLE ? nullptr : "STATION_BUSY";
    }
    default:
        return "NOT_SUPPORTED";
    }
#endif
}

static void answerCommand(const pegatron_command &command, const char *reason)
{
    pegatron_ack ack{};
    snprintf(ack.request_id, sizeof ack.request_id, "%s", command.request_id);
    snprintf(ack.reason, sizeof ack.reason, "%s", reason ? reason : "OK");
    ack.executed = reason == nullptr;
    ack.mode = sorting_enabled ? PEGATRON_SORTING : PEGATRON_IDLE; // Read back after acting.
    queue_try_add(&ack_queue, &ack);
}

static void runCommands()
{
    pegatron_command command;
    while (queue_try_remove(&command_queue, &command))
    {
        const char *reason = denyReason(command.action, command.station);
        bool answer_now = true;
        if (!reason)
        {
            const uint32_t now = millis();
#if USE_SORTER_ENGINE
            if (command.action == PEGATRON_ENABLE)
            {
                if (system_fsm.state() == sorter_core::SystemState::Fault)
                {
                    system_fsm.request_reset(false);
                }
                system_fsm.request_start();
                sorting_enabled = (system_fsm.state() == sorter_core::SystemState::Running);
            }
            else if (command.action == PEGATRON_PAUSE)
            {
                system_fsm.request_stop();
                sorting_enabled = false;
                for (Station &s : stations)
                { // Release at once, drop pending delayed pushes.
                    stationRelease(s, now);
                    abortWebCalib(s, "PAUSED");
                    s.detector.reset();
                    s.state = ST_IDLE;
                }
                relayUpdate();
            }
            else if (command.action == PEGATRON_CALIBRATE)
            {
                Station &s = stations[command.station - 1];
                s.web_calib_active = true;
                s.web_calib_start_ms = now;
                s.web_calib_count = 0;
                s.web_calib_cmd = command;
                s.detector.reset();
                answer_now = false;
                printf("[%s] WEB CALIB: bat dau thu 30 mau mat bang trong...\n", s.name);
            }
            else if (command.action == PEGATRON_SET_REFERENCE)
            {
                const double new_h0 = command.reference_mm_x10 / 10.0;
                if (command.reference_mm_x10 < 500 || command.reference_mm_x10 > 2500 ||
                    new_h0 >= static_cast<double>(MAX_VALID_RANGE_MM))
                {
                    reason = "REFERENCE_OUT_OF_RANGE";
                }
                else
                {
                    Station &s = stations[command.station - 1];
                    s.detector_cfg.h0_mm = new_h0;
                    s.detector.set_config(s.detector_cfg);
                    s.detector.reset();
                    syncStationRawBounds(s);
                    s.manual_h0 = true;
                    ++s.calib_seq;
                    saveStationConfigToFlash();
                    printf("[%s] CHINH TAY H0=%.1fmm (da luu Flash)\n", s.name, new_h0);
                }
            }
            else
            { // PEGATRON_TEST: one normal pulse; the state machine ends it.
                Station &s = stations[command.station - 1];
                stationManualTest(s, now);
            }
#else
            if (command.action == PEGATRON_ENABLE)
            {
                sorting_enabled = true;
            }
            else if (command.action == PEGATRON_PAUSE)
            {
                sorting_enabled = false;
                for (Station &s : stations)
                { // Release at once, drop pending delayed pushes.
                    s.q_count = s.q_head = s.q_tail = 0;
                    if (s.state == ST_ACTIVE)
                    {
                        solenoidSet(s, false);
                        s.state = ST_WAIT_CLEAR;
                    }
                }
            }
            else
            { // PEGATRON_TEST: one normal pulse; the state machine ends it.
                Station &s = stations[command.station - 1];
                solenoidSet(s, true);
                s.state = ST_ACTIVE;
                s.state_start_ms = now;
            }
#endif
        }
        if (answer_now)
            answerCommand(command, reason);
    }
}

static pegatron_snapshot makeSnapshot()
{
    const int references[] = {PEGATRON_REFERENCE_1_MM, PEGATRON_REFERENCE_2_MM};
    pegatron_snapshot snapshot{};
#if USE_SORTER_ENGINE
    snapshot.estop = estopTriggered() ? PEGATRON_TRUE : PEGATRON_FALSE;
    const auto fsm_state = system_fsm.state();
    snapshot.mode = (fsm_state == sorter_core::SystemState::Fault ||
                     fsm_state == sorter_core::SystemState::Estop)
                        ? PEGATRON_FAULT
                        : (sorting_enabled ? PEGATRON_SORTING : PEGATRON_IDLE);
#else
    snapshot.mode = sorting_enabled ? PEGATRON_SORTING : PEGATRON_IDLE;
#endif
    snapshot.deny[0] = denyReason(PEGATRON_ENABLE, 0);
    snapshot.deny[1] = denyReason(PEGATRON_PAUSE, 0);
    snapshot.deny[2] = denyReason(PEGATRON_TEST, 1);
    snapshot.deny[3] = denyReason(PEGATRON_TEST, 2);
    snapshot.deny[4] = denyReason(PEGATRON_CALIBRATE, 1);
    snapshot.deny[5] = denyReason(PEGATRON_CALIBRATE, 2);
    snapshot.deny[6] = denyReason(PEGATRON_SET_REFERENCE, 1);
    snapshot.deny[7] = denyReason(PEGATRON_SET_REFERENCE, 2);
    for (unsigned i = 0; i < 2; ++i)
    {
        const Station &source = stations[i];
        pegatron_station &target = snapshot.station[i];
        const bool valid = source.sensor_ok && source.has_valid_target;
#if USE_SORTER_ENGINE
        const int ref = source.detector_cfg.h0_mm > 0.0
                            ? static_cast<int>(source.detector_cfg.h0_mm + 0.5)
                            : references[i];
#else
        const int ref = references[i];
#endif
        const int height = ref - source.distance_mm;
        target.sample_valid = target.distance_known = valid;
        target.distance_mm = source.distance_mm;
        target.push_count = source.push_count;
        target.reference_known = ref > 0;
        target.reference_mm = ref;
#if USE_SORTER_ENGINE
        target.calib_seq = source.calib_seq;
#endif
        target.height_known = valid && target.reference_known && height >= -2000 && height <= 2000;
        target.height_mm = target.height_known ? height : 0;
        snapshot.tof_unavailable[i] = !source.sensor_ok;
    }
#if USE_SORTER_ENGINE
    snapshot.tray_confirmed[0] = true;
    snapshot.tray_confirmed[1] = true;
    snapshot.tray_confirmed[2] = true;
    snapshot.tray_count[0] = stations[1].total_count;
    snapshot.tray_count[1] = tray_m_count;
    snapshot.tray_count[2] = stations[0].total_count;
    const auto bs = belt_speed.snapshot(beltSpeedRunning());
    snapshot.belt.speed_known = bs.speed_known;
    snapshot.belt.speed_mm_s_x10 = toTenths(bs.speed_mm_s);
    snapshot.belt.last_known = bs.last_known;
    snapshot.belt.last_mm_s_x10 = toTenths(bs.last_mm_s);
    snapshot.belt.calibrated = bs.calibrated;
    snapshot.belt.source = static_cast<pegatron_speed_source>(bs.source);
    snapshot.belt.distance_mm = static_cast<uint16_t>(bs.distance_mm + 0.5);
    snapshot.belt.effective_lm_mm_x10 = static_cast<uint16_t>(toTenths(bs.effective_lm_mm));
    snapshot.belt.sample_count = bs.sample_count;
    snapshot.config.l_min_mm_x10 = static_cast<uint16_t>(toTenths(stations[0].detector_cfg.l_min_mm));
    snapshot.config.l_max_mm_x10 = static_cast<uint16_t>(toTenths(stations[0].detector_cfg.l_max_mm));
    snapshot.config.m_min_mm_x10 = static_cast<uint16_t>(toTenths(stations[0].detector_cfg.m_min_mm));
    snapshot.config.m_max_mm_x10 = static_cast<uint16_t>(toTenths(stations[0].detector_cfg.m_max_mm));
    snapshot.config.s1_on_ms = static_cast<uint16_t>(stations[0].on_time_ms);
    snapshot.config.s2_on_ms = static_cast<uint16_t>(stations[1].on_time_ms);
    snapshot.config.min_off_ms = static_cast<uint16_t>(station_min_off_ms);
    snapshot.config.known = true;
#endif
    return snapshot;
}

static void networkWorker()
{
    const pegatron_settings settings = {
        "pico-01", PEGATRON_WIFI_SSID, PEGATRON_WIFI_PASSWORD, PEGATRON_BROKER_IPV4,
        "pico-01", PEGATRON_MQTT_PASSWORD, PEGATRON_BROKER_PORT, PEGATRON_WIFI_PROFILE_ID,
        &command_queue, &ack_queue, &config_queue, &config_ack_queue};
    if (!pegatron_monitor_init(&settings))
    {
        printf("[NET] Khoi tao Wi-Fi/MQTT that bai. Broker=%s:%u\n",
               settings.broker_ipv4, (unsigned)settings.mqtt_port);
        while (true)
            sleep_ms(1000);
    }
    pegatron_snapshot snapshot{};
    pegatron_snapshot next{};
    bool have_snapshot = false;
    uint32_t last_blink = 0;
    bool led_state = false;
    while (true)
    {
        bool changed = false;
        while (queue_try_remove(&snapshot_queue, &next))
        {
            changed |= !have_snapshot || next.mode != snapshot.mode || next.estop != snapshot.estop ||
                       next.tof_unavailable[0] != snapshot.tof_unavailable[0] ||
                       next.tof_unavailable[1] != snapshot.tof_unavailable[1] ||
                       next.station[0].reference_mm != snapshot.station[0].reference_mm ||
                       next.station[1].reference_mm != snapshot.station[1].reference_mm ||
                       next.station[0].calib_seq != snapshot.station[0].calib_seq ||
                       next.station[1].calib_seq != snapshot.station[1].calib_seq ||
                       next.belt.sample_count != snapshot.belt.sample_count ||
                       next.belt.source != snapshot.belt.source ||
                       memcmp(&next.config, &snapshot.config, sizeof next.config) != 0;
            snapshot = next;
            have_snapshot = true;
        }
        if (have_snapshot)
            pegatron_monitor_tick(&snapshot, changed);
        const uint32_t now = millis();
        if (now - last_blink >= 500)
        {
            last_blink = now;
            led_state = !led_state;
            cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, led_state);
        }
        sleep_ms(2);
    }
}

#if USE_SORTER_ENGINE
static const char *fsmStateName(sorter_core::SystemState st)
{
    switch (st)
    {
    case sorter_core::SystemState::Init:
        return "INIT";
    case sorter_core::SystemState::Idle:
        return "IDLE";
    case sorter_core::SystemState::Running:
        return "RUNNING";
    case sorter_core::SystemState::Manual:
        return "MANUAL";
    case sorter_core::SystemState::Calib:
        return "CALIB";
    case sorter_core::SystemState::Fault:
        return "FAULT";
    case sorter_core::SystemState::Estop:
        return "ESTOP";
    }
    return "?";
}

static void runCalibC1(bool interactive = false)
{
    const bool was_running = (system_fsm.state() == sorter_core::SystemState::Running);
    if (was_running)
    {
        system_fsm.request_stop();
        sorting_enabled = false;
        belt_speed.on_belt_stopped();
    }
    const uint32_t t_now = millis();
    for (Station &s : stations)
    {
        s.manual_test_active = false;
        abortWebCalib(s, "LOCAL_OVERRIDE");
        stationRelease(s, t_now);
    }

    printf("[CLI] Dang thu 30 mau bang tai trong cho C1 (toi da 2.5s)...\n");
    constexpr std::size_t C1_TARGET = 30;
    double samples[2][C1_TARGET]{};
    std::size_t count[2]{};
    const uint32_t t_start = millis();

    while ((count[0] < C1_TARGET || count[1] < C1_TARGET) &&
           (millis() - t_start < 2500))
    {
        for (int i = 0; i < 2; ++i)
        {
            if (stations[i].sensor_ok && count[i] < C1_TARGET && tofRead(stations[i]) &&
                stations[i].raw_status == 0 && stations[i].raw_mm > 0 && stations[i].raw_mm < MAX_VALID_RANGE_MM)
            {
                samples[i][count[i]++] = static_cast<double>(stations[i].raw_mm);
            }
        }
        sleep_ms(2);
    }

    for (int i = 0; i < 2; ++i)
    {
        Station &s = stations[i];
        if (!interactive && s.manual_h0)
        {
            printf("[%s] Giu moc H0=%.1fmm chinh tay tu Flash (bo qua calib boot)\n",
                   s.name, s.detector_cfg.h0_mm);
            continue;
        }
        if (count[i] == 0)
        {
            printf("[%s] CALIB C1 BO QUA: khong co du lieu ToF\n", s.name);
            continue;
        }
        const auto res = sorter_core::compute_c1_baseline(samples[i], count[i], 1.0);
        if (res.h0_mm < 75.0 || res.h0_mm > 120.0)
        {
            printf("[%s] CALIB C1 BO QUA: H0=%.1fmm bat thuong (co vat che ToF luc bat nguon?) -> giu H0=%.1fmm\n",
                   s.name, res.h0_mm, s.detector_cfg.h0_mm);
            continue;
        }
        printf("[%s] CALIB C1 (%u mau): H0=%.1fmm, sigma0=%.2fmm -> %s\n",
               s.name, (unsigned)res.valid_count, res.h0_mm, res.sigma_mm,
               res.ok ? "DAT" : "NHIEU (>1mm)");
        s.detector_cfg.h0_mm = res.h0_mm;
        s.detector.set_config(s.detector_cfg);
        s.detector.reset();
        syncStationRawBounds(s);
        s.manual_h0 = false;
        if (interactive)
            ++s.calib_seq;
    }
    if (interactive)
        saveStationConfigToFlash();

    if (was_running && !controlBlockReason())
    {
        system_fsm.request_start();
        sorting_enabled = (system_fsm.state() == sorter_core::SystemState::Running);
    }
}

#define CFG_FLASH_MAGIC 0x50474331u
#define CFG_FLASH_VERSION 3u
#define CFG_FLASH_OFFSET (PICO_FLASH_SIZE_BYTES - 2u * FLASH_SECTOR_SIZE)

struct StationConfigBlobV1
{
    uint32_t magic;
    uint16_t version;
    uint16_t l_min_x10;
    uint16_t l_max_x10;
    uint16_t m_min_x10;
    uint16_t m_max_x10;
    uint16_t s1_on_ms;
    uint16_t s2_on_ms;
    uint16_t min_off_ms;
    uint16_t reserved;
    uint32_t checksum;
};

struct StationConfigBlobV2
{
    uint32_t magic;
    uint16_t version;
    uint16_t l_min_x10;
    uint16_t l_max_x10;
    uint16_t m_min_x10;
    uint16_t m_max_x10;
    uint16_t s1_on_ms;
    uint16_t s2_on_ms;
    uint16_t min_off_ms;
    uint16_t h0_1_x10;
    uint16_t h0_2_x10;
    uint32_t checksum;
};

struct StationConfigBlob
{
    uint32_t magic;
    uint16_t version;
    uint16_t l_min_x10;
    uint16_t l_max_x10;
    uint16_t m_min_x10;
    uint16_t m_max_x10;
    uint16_t s1_on_ms;
    uint16_t s2_on_ms;
    uint16_t min_off_ms;
    uint16_t h0_1_x10;
    uint16_t h0_2_x10;
    uint8_t manual_h0_mask;
    uint8_t reserved;
    uint32_t checksum;
};
static_assert(sizeof(StationConfigBlob) <= FLASH_PAGE_SIZE, "StationConfigBlob must fit in one flash page");

template <typename Blob>
static uint32_t stationConfigChecksum(const Blob &b)
{
    const uint8_t *p = reinterpret_cast<const uint8_t *>(&b);
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < offsetof(Blob, checksum); ++i)
    {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}

static pegatron_station_config currentStationConfig()
{
    pegatron_station_config cfg{};
    cfg.l_min_mm_x10 = static_cast<uint16_t>(toTenths(stations[0].detector_cfg.l_min_mm));
    cfg.l_max_mm_x10 = static_cast<uint16_t>(toTenths(stations[0].detector_cfg.l_max_mm));
    cfg.m_min_mm_x10 = static_cast<uint16_t>(toTenths(stations[0].detector_cfg.m_min_mm));
    cfg.m_max_mm_x10 = static_cast<uint16_t>(toTenths(stations[0].detector_cfg.m_max_mm));
    cfg.s1_on_ms = static_cast<uint16_t>(stations[0].on_time_ms);
    cfg.s2_on_ms = static_cast<uint16_t>(stations[1].on_time_ms);
    cfg.min_off_ms = static_cast<uint16_t>(station_min_off_ms);
    cfg.known = true;
    return cfg;
}

static bool sameStationConfig(const pegatron_station_config &a, const pegatron_station_config &b)
{
    return a.known && b.known &&
           a.l_min_mm_x10 == b.l_min_mm_x10 &&
           a.l_max_mm_x10 == b.l_max_mm_x10 &&
           a.m_min_mm_x10 == b.m_min_mm_x10 &&
           a.m_max_mm_x10 == b.m_max_mm_x10 &&
           a.s1_on_ms == b.s1_on_ms &&
           a.s2_on_ms == b.s2_on_ms &&
           a.min_off_ms == b.min_off_ms;
}

static void flashWriteCfgPage(void *page)
{
    flash_range_erase(CFG_FLASH_OFFSET, FLASH_SECTOR_SIZE);
    flash_range_program(CFG_FLASH_OFFSET, static_cast<const uint8_t *>(page), FLASH_PAGE_SIZE);
}

static void saveStationConfigToFlash()
{
    const pegatron_station_config cur = currentStationConfig();
    StationConfigBlob blob{};
    blob.magic = CFG_FLASH_MAGIC;
    blob.version = CFG_FLASH_VERSION;
    blob.l_min_x10 = cur.l_min_mm_x10;
    blob.l_max_x10 = cur.l_max_mm_x10;
    blob.m_min_x10 = cur.m_min_mm_x10;
    blob.m_max_x10 = cur.m_max_mm_x10;
    blob.s1_on_ms = cur.s1_on_ms;
    blob.s2_on_ms = cur.s2_on_ms;
    blob.min_off_ms = cur.min_off_ms;
    blob.h0_1_x10 = static_cast<uint16_t>(toTenths(stations[0].detector_cfg.h0_mm));
    blob.h0_2_x10 = static_cast<uint16_t>(toTenths(stations[1].detector_cfg.h0_mm));
    blob.manual_h0_mask = static_cast<uint8_t>((stations[0].manual_h0 ? 1u : 0u) | (stations[1].manual_h0 ? 2u : 0u));
    blob.checksum = stationConfigChecksum(blob);

    uint8_t page[FLASH_PAGE_SIZE];
    memset(page, 0xFF, sizeof page);
    memcpy(page, &blob, sizeof blob);

    int rc = PICO_OK;
    if (core1_network_started)
    {
        rc = flash_safe_execute(flashWriteCfgPage, page, 1000);
    }
    else
    {
        const uint32_t irq = save_and_disable_interrupts();
        flashWriteCfgPage(page);
        restore_interrupts(irq);
    }
    if (rc == PICO_OK)
        printf("[CFG] Da luu cau hinh vao Flash.\n");
    else
        printf("[CFG] CANH BAO: Khong luu duoc Flash (rc=%d).\n", rc);
}

static bool applyStationConfig(double l_min, double l_max, double m_min, double m_max,
                               uint32_t s1_on, uint32_t s1_td,
                               uint32_t s2_on, uint32_t s2_td, uint32_t min_off,
                               bool persist_flash = false)
{
    if (system_fsm.state() != sorter_core::SystemState::Idle ||
        stations[0].web_calib_active || stations[1].web_calib_active ||
        !sorter_core::is_finite(l_min) || !sorter_core::is_finite(l_max) ||
        !sorter_core::is_finite(m_min) || !sorter_core::is_finite(m_max) ||
        l_min < 0.0 || l_min >= l_max || l_max > 300.0 ||
        m_min <= S_HEIGHT_MIN_MM || m_min >= m_max || m_max > 300.0 ||
        s1_on < 50 || s1_on > 600 ||
        s2_on < 50 || s2_on > 600 ||
        s1_td != 0 || s2_td != 0 || // LM393 xac nhan vi tri; do tre ToF khong dung
        min_off < 40 || min_off > 500)
    {
        return false;
    }
    station_min_off_ms = min_off;
    const uint32_t on_vals[2] = {s1_on, s2_on};
    const uint32_t td_vals[2] = {s1_td, s2_td};
    for (int i = 0; i < 2; ++i)
    {
        Station &s = stations[i];
        stationRelease(s, millis());
        s.on_time_ms = on_vals[i];
        if (s.servo)
            s.servo_gate.push_ms = on_vals[i];
        s.travel_delay_ms = td_vals[i];
        s.geometry.fallback_delay_ms = td_vals[i];
        s.detector_cfg.use_ranges = true;
        s.detector_cfg.l_min_mm = l_min;
        s.detector_cfg.l_max_mm = l_max;
        s.detector_cfg.m_min_mm = m_min;
        s.detector_cfg.m_max_mm = m_max;
        s.detector.set_config(s.detector_cfg);
        s.actuator.set_config(sorter_core::SolenoidConfig{
            s.on_time_ms, SOLENOID_MAX_ON_MS, 60000, SOLENOID_RATED_DUTY, 0.80, min_off});
        syncStationRawBounds(s);
    }
    printf("[CFG] OK L=[%.1f,%.1f] M=[%.1f,%.1f] S1=(on=%lu,td=%lu) S2=(on=%lu,td=%lu) OFF=%lu\n",
           l_min, l_max, m_min, m_max,
           (unsigned long)s1_on, (unsigned long)s1_td,
           (unsigned long)s2_on, (unsigned long)s2_td, (unsigned long)min_off);
    if (persist_flash)
        saveStationConfigToFlash();
    return true;
}

static void loadStationConfigFromFlash()
{
    StationConfigBlob blob{};
    memcpy(&blob, reinterpret_cast<const void *>(XIP_BASE + CFG_FLASH_OFFSET), sizeof blob);
    if (blob.magic == CFG_FLASH_MAGIC && blob.version == CFG_FLASH_VERSION &&
        blob.checksum == stationConfigChecksum(blob))
    {
        if (PEGATRON_REFERENCE_1_MM <= 0 && blob.h0_1_x10 >= 500 && blob.h0_1_x10 <= 2500)
        {
            stations[0].detector_cfg.h0_mm = blob.h0_1_x10 / 10.0;
            stations[0].manual_h0 = (blob.manual_h0_mask & 1u) != 0;
        }
        if (PEGATRON_REFERENCE_2_MM <= 0 && blob.h0_2_x10 >= 500 && blob.h0_2_x10 <= 2500)
        {
            stations[1].detector_cfg.h0_mm = blob.h0_2_x10 / 10.0;
            stations[1].manual_h0 = (blob.manual_h0_mask & 2u) != 0;
        }
        if (applyStationConfig(blob.l_min_x10 / 10.0, blob.l_max_x10 / 10.0,
                               blob.m_min_x10 / 10.0, blob.m_max_x10 / 10.0,
                               blob.s1_on_ms, 0, blob.s2_on_ms, 0, blob.min_off_ms, false))
        {
            printf("[CFG] Da nap cau hinh & H0=(%.1f, %.1f) luu san tu Flash (mask=%u).\n",
                   stations[0].detector_cfg.h0_mm, stations[1].detector_cfg.h0_mm,
                   (unsigned)blob.manual_h0_mask);
        }
        return;
    }

    StationConfigBlobV2 v2{};
    memcpy(&v2, reinterpret_cast<const void *>(XIP_BASE + CFG_FLASH_OFFSET), sizeof v2);
    if (v2.magic == CFG_FLASH_MAGIC && v2.version == 2u &&
        v2.checksum == stationConfigChecksum(v2))
    {
        if (PEGATRON_REFERENCE_1_MM <= 0 && v2.h0_1_x10 >= 750 && v2.h0_1_x10 <= 1200)
            stations[0].detector_cfg.h0_mm = v2.h0_1_x10 / 10.0;
        if (PEGATRON_REFERENCE_2_MM <= 0 && v2.h0_2_x10 >= 750 && v2.h0_2_x10 <= 1200)
            stations[1].detector_cfg.h0_mm = v2.h0_2_x10 / 10.0;
        if (applyStationConfig(v2.l_min_x10 / 10.0, v2.l_max_x10 / 10.0,
                               v2.m_min_x10 / 10.0, v2.m_max_x10 / 10.0,
                               v2.s1_on_ms, 0, v2.s2_on_ms, 0, v2.min_off_ms, false))
        {
            printf("[CFG] Da nap cau hinh & H0=(%.1f, %.1f) luu san tu Flash (v2).\n",
                   stations[0].detector_cfg.h0_mm, stations[1].detector_cfg.h0_mm);
        }
        return;
    }

    StationConfigBlobV1 v1{};
    memcpy(&v1, reinterpret_cast<const void *>(XIP_BASE + CFG_FLASH_OFFSET), sizeof v1);
    if (v1.magic != CFG_FLASH_MAGIC || v1.version != 1u ||
        v1.checksum != stationConfigChecksum(v1))
    {
        return;
    }
    if (applyStationConfig(v1.l_min_x10 / 10.0, v1.l_max_x10 / 10.0,
                           v1.m_min_x10 / 10.0, v1.m_max_x10 / 10.0,
                           v1.s1_on_ms, 0, v1.s2_on_ms, 0, v1.min_off_ms, false))
    {
        printf("[CFG] Da nap cau hinh luu san tu Flash (v1).\n");
    }
}

static void runConfigs()
{
    pegatron_station_config msg{};
    while (queue_try_remove(&config_queue, &msg))
    {
        pegatron_config_ack ack{};
        const pegatron_station_config cur = currentStationConfig();
        if (sameStationConfig(msg, cur))
        {
            ack.ok = true;
            snprintf(ack.reason, sizeof ack.reason, "OK");
            ack.config = cur;
            queue_try_add(&config_ack_queue, &ack);
            continue;
        }
        const bool ok = applyStationConfig(
            msg.l_min_mm_x10 / 10.0, msg.l_max_mm_x10 / 10.0,
            msg.m_min_mm_x10 / 10.0, msg.m_max_mm_x10 / 10.0,
            msg.s1_on_ms, 0, msg.s2_on_ms, 0, msg.min_off_ms, true);
        if (ok)
        {
            ack.ok = true;
            snprintf(ack.reason, sizeof ack.reason, "OK");
        }
        else
        {
            ack.ok = false;
            const auto st = system_fsm.state();
            const char *reason = st == sorter_core::SystemState::Running ? "SORTING_ACTIVE"
                               : st == sorter_core::SystemState::Estop   ? "ESTOP_ACTIVE"
                               : st == sorter_core::SystemState::Fault   ? "FAULT_ACTIVE"
                               : (stations[0].web_calib_active || stations[1].web_calib_active) ? "BUSY"
                                                                         : "BAD_CONFIG";
            snprintf(ack.reason, sizeof ack.reason, "%s", reason);
            printf("[CFG] TU CHOI qua MQTT: %s\n", reason);
        }
        ack.config = currentStationConfig();
        queue_try_add(&config_ack_queue, &ack);
    }
}

static void handleSerialCommands()
{
    static bool reading_cfg = false;
    static char cfg_buf[128]{};
    static size_t cfg_len = 0;

    if (reading_cfg)
    {
        for (;;)
        {
            const int ch = getchar_timeout_us(0);
            if (ch == PICO_ERROR_TIMEOUT)
                return;
            if (ch == '\r' || ch == '\n')
            {
                cfg_buf[cfg_len] = '\0';
                double v1 = 0.0, v2 = 0.0, v3 = 0.0, v4 = 0.0;
                unsigned long a = 0, b = 0, c = 0, d = 0, e = 0;
                bool ok = false;
                if (sscanf(cfg_buf, "%lf %lf %lf %lf %lu %lu %lu %lu %lu",
                           &v1, &v2, &v3, &v4, &a, &b, &c, &d, &e) == 9)
                {
                    ok = applyStationConfig(v1, v2, v3, v4,
                                            (uint32_t)a, (uint32_t)b,
                                            (uint32_t)c, (uint32_t)d, (uint32_t)e, true);
                }
                else if (sscanf(cfg_buf, "%lf %lf %lu %lu %lu %lu %lu",
                                &v1, &v2, &a, &b, &c, &d, &e) == 7 &&
                         v1 > 0.0 && v2 > v1)
                {
                    ok = applyStationConfig(v2, 200.0, v1, v2,
                                            (uint32_t)a, (uint32_t)b,
                                            (uint32_t)c, (uint32_t)d, (uint32_t)e, true);
                }
                if (!ok)
                    printf("[CFG] ERR: %s\n", cfg_buf);
                reading_cfg = false;
                cfg_len = 0;
                return;
            }
            if (cfg_len + 1 < sizeof cfg_buf)
            {
                cfg_buf[cfg_len++] = static_cast<char>(ch);
            }
        }
    }

    const int ch = getchar_timeout_us(0);
    if (ch == PICO_ERROR_TIMEOUT || ch == '\r' || ch == '\n')
        return;

    const uint32_t now = millis();
    if (ch == 'k' || ch == 'K')
    {
        reading_cfg = true;
        cfg_len = 0;
        return;
    }
    if (ch == 'c' || ch == 'C')
    {
        runCalibC1(true);
    }
    else if (ch == 'p' || ch == 'P')
    {
        if (system_fsm.state() == sorter_core::SystemState::Running)
        {
            system_fsm.request_stop();
            sorting_enabled = false;
            for (Station &s : stations)
            {
                s.manual_test_active = false;
                stationRelease(s, now);
                s.detector.reset();
                s.state = ST_IDLE;
            }
            printf("[CLI] -> PAUSE (IDLE)\n");
        }
        else
        {
            if (const char *reason = controlBlockReason())
            {
                printf("[CLI] START TU CHOI: %s\n", reason);
                return;
            }
            if (system_fsm.state() == sorter_core::SystemState::Fault)
            {
                system_fsm.request_reset(false);
            }
            const auto r = system_fsm.request_start();
            sorting_enabled = (system_fsm.state() == sorter_core::SystemState::Running);
            printf("[CLI] -> START: %s (%s)\n", r.ok ? "RUNNING" : "TU CHOI", r.reason);
        }
    }
    else if (ch == '1' || ch == '2')
    {
        if (const char *reason = controlBlockReason())
        {
            printf("[CLI] TEST TU CHOI: %s\n", reason);
            return;
        }
        if (system_fsm.state() != sorter_core::SystemState::Idle &&
            system_fsm.state() != sorter_core::SystemState::Running)
        {
            printf("[CLI] Dang %s - khong the test Servo.\n",
                   fsmStateName(system_fsm.state()));
            return;
        }
        Station &s = stations[(ch == '1') ? 0 : 1];
        if (!s.sensor_ok)
        {
            printf("[%s] CANH BAO: ToF chua san sang nhung van cho phep test Servo...\n", s.name);
        }
        stationManualTest(s, now);
    }
    else if (ch == 's' || ch == 'S')
    {
        printf("[STATUS] FSM=%s | H0=(%.1f, %.1f) L=[%.1f,%.1f] M=[%.1f,%.1f] | S1=(on=%lu,td=%lu) S2=(on=%lu,td=%lu) | ",
               fsmStateName(system_fsm.state()),
               stations[0].detector_cfg.h0_mm, stations[1].detector_cfg.h0_mm,
               stations[0].detector_cfg.l_min_mm, stations[0].detector_cfg.l_max_mm,
               stations[0].detector_cfg.m_min_mm, stations[0].detector_cfg.m_max_mm,
               (unsigned long)stations[0].on_time_ms, (unsigned long)stations[0].travel_delay_ms,
               (unsigned long)stations[1].on_time_ms, (unsigned long)stations[1].travel_delay_ms);
        printf("T1(tot=%lu,push=%lu) T2(tot=%lu,push=%lu,miss=%lu)\n",
               (unsigned long)stations[0].total_count, (unsigned long)stations[0].push_count,
               (unsigned long)stations[1].total_count, (unsigned long)stations[1].push_count,
               (unsigned long)stations[1].missed_count);
        printf("[TOF1] raw=%u status=%u bad=%lu det_state=%u H0=%.1f missed=%lu\n",
               (unsigned)stations[0].raw_mm, (unsigned)stations[0].raw_status,
               (unsigned long)stations[0].bad_samples, (unsigned)stations[0].detector.state(),
               stations[0].detector_cfg.h0_mm, (unsigned long)stations[0].missed_count);
        for (const Station &s : stations)
        {
            printf("[%s SERVO] LM393_DO=%u active=%u stage=%u pulse=%u us (HOME=%u PUSH=%u) push_ms=%lu miss=%lu\n",
                   s.name, (unsigned)lm393Raw(s), (unsigned)lm393Active(s), (unsigned)s.servo_gate.stage,
                   (unsigned)s.servo_us, (unsigned)s.servo_home_us, (unsigned)s.servo_push_us,
                   (unsigned long)s.servo_gate.push_ms, (unsigned long)s.missed_count);
        }
        const auto bs = belt_speed.snapshot(beltSpeedRunning());
        printf("[SPEED] v=%.1f mm/s (%.2f cm/s) | last=%.1f | src=%u | cal=%u | d_eff=%.1f mm | n=%lu\n",
               bs.speed_known ? bs.speed_mm_s : 0.0,
               bs.speed_known ? bs.speed_mm_s / 10.0 : 0.0,
               bs.last_known ? bs.last_mm_s : 0.0,
               (unsigned)bs.source, bs.calibrated ? 1u : 0u, bs.effective_lm_mm,
               (unsigned long)bs.sample_count);
    }
    else if (ch == '?' || ch == 'h' || ch == 'H')
    {
        printf("[CLI] c=Calib H0 | p=Pause/Run | 1/2=Test servo | s=Status | k <l_min> <l_max> <m_min> <m_max> <s1_on> 0 <s2_on> 0 <off>\n");
    }
}
#endif

int main()
{
    stdio_init_all();

#if USE_SORTER_ENGINE
    const uint extra_pins[] = {18, 22};
    for (const uint pin : extra_pins)
    {
        gpio_init(pin);
        gpio_set_dir(pin, GPIO_IN);
        gpio_pull_up(pin);
    }
    control_panel::init();
#endif

    for (int i = 0; i < 30 && !stdio_usb_connected(); i++)
        sleep_ms(100);
    printf("\n=======================================================\n");
    printf("   BANG TAI PHAN LOAI TU DONG - Raspberry Pi Pico 2 W   \n");
    printf("=======================================================\n");
#if USE_SORTER_ENGINE
    printf("[CLI] c=Calib H0 | p=Pause/Run | 1/2=Test servo | s=Status\n");
#endif

    for (int i = 0; i < 2; i++)
    {
        Station &s = stations[i];
        s.state = ST_IDLE;
        s.distance_mm = MAX_VALID_RANGE_MM;
        s.has_valid_target = false;
        s.total_count = 0;
        s.q_head = s.q_tail = s.q_count = 0;
#if USE_SORTER_ENGINE
        const int configured_ref = (i == 0) ? PEGATRON_REFERENCE_1_MM : PEGATRON_REFERENCE_2_MM;
        const double ref_mm = configured_ref > 0 ? static_cast<double>(configured_ref) : DEFAULT_H0_MM;
        sorter_core::StationConfig cfg{};
        cfg.station = static_cast<unsigned>(i + 1);
        cfg.h0_mm = ref_mm;
        cfg.detect_delta_mm = DETECT_DELTA_MM;
        cfg.clear_delta_mm = CLEAR_DELTA_MM;
        cfg.threshold_sm_mm = THRESHOLD_SM_MM;
        cfg.threshold_ml_mm = THRESHOLD_ML_MM;
        cfg.use_ranges = true;
        cfg.l_min_mm = L_HEIGHT_MIN_MM;
        cfg.l_max_mm = L_HEIGHT_MAX_MM;
        cfg.m_min_mm = M_HEIGHT_MIN_MM;
        cfg.m_max_mm = M_HEIGHT_MAX_MM;
        cfg.s_min_mm = S_HEIGHT_MIN_MM;
        cfg.start_samples = 2;
        cfg.min_valid_samples = MIN_VALID_SAMPLES;
        cfg.clear_samples = 3;
        cfg.max_valid_distance_mm = static_cast<double>(MAX_VALID_RANGE_MM);
        s.detector_cfg = cfg;
        if (!s.detector.set_config(s.detector_cfg))
        {
            printf("[%s] LOI CAU HINH ItemDetector (h0=%.1f min_samples=%u)!\n",
                   s.name, s.detector_cfg.h0_mm, (unsigned)s.detector_cfg.min_valid_samples);
        }
        s.actuator = sorter_core::SolenoidActuator(
            sorter_core::SolenoidConfig{s.on_time_ms, SOLENOID_MAX_ON_MS, 60000, SOLENOID_RATED_DUTY, 0.80, SOLENOID_MIN_OFF_MS});
        s.geometry = sorter_core::TriggerGeometry{0.0, 0.0, 0.0, 0.0, 0.0, s.travel_delay_ms};
        s.missed_count = 0;
        s.manual_test_active = false;
        s.servo = true;
        s.position_pin = (i == 0) ? LM393_1_PIN : LM393_2_PIN;
        s.servo_home_us = (i == 0) ? SERVO1_HOME_US : SERVO2_HOME_US;
        s.servo_push_us = (i == 0) ? SERVO1_PUSH_US : SERVO2_PUSH_US;
#endif
        if (s.servo)
            servoInit(s);
        else
            solenoidInit(s.sol_pin);
        tofInit(s);
    }
#if USE_SORTER_ENGINE
    system_fsm.init_ok();
    sorting_enabled = (system_fsm.state() == sorter_core::SystemState::Running);
    loadStationConfigFromFlash();
    // No fixed reference -> measure H0 on the EMPTY belt at boot (Flash value acts as fallback).
    if (PEGATRON_REFERENCE_1_MM <= 0 || PEGATRON_REFERENCE_2_MM <= 0)
    {
        printf("[BOOT] De BANG TAI TRONG: tu do H0...\n");
        runCalibC1(false);
    }
#if AUTO_START_ON_BOOT
    {
        const bool estop = estopTriggered();
        const bool stop = stopOpen();
        system_fsm.update_inputs(stop, estop);
        if (!estop && !stop && RELAY_ACTIVE_LEVEL >= 0)
        {
            system_fsm.request_start();
        }
        sorting_enabled = (system_fsm.state() == sorter_core::SystemState::Running);
        relayUpdate();
        printf("[BOOT] AUTO-START: %s\n",
               sorting_enabled ? "RUNNING" : (controlBlockReason() ? controlBlockReason() : "IDLE"));
    }
#endif
#endif

    const bool network_enabled = (ENABLE_WIFI != 0) && (PEGATRON_WIFI_SSID[0] != '\0');
    if (network_enabled)
    {
        queue_init(&snapshot_queue, sizeof(pegatron_snapshot), 4);
        queue_init(&command_queue, sizeof(pegatron_command), 4);
        queue_init(&ack_queue, sizeof(pegatron_ack), 4);
        queue_init(&config_queue, sizeof(pegatron_station_config), 2);
        queue_init(&config_ack_queue, sizeof(pegatron_config_ack), 2);
        flash_safe_execute_core_init(); // Lets core 1 save Wi-Fi credentials to flash.
        core1_network_started = true;
        multicore_launch_core1_with_stack(networkWorker, network_stack, sizeof network_stack);
    }
    else
    {
        printf("[NET] Wi-Fi tam tat: %s\n", ENABLE_WIFI ? "UF2 chua co SSID" : "ENABLE_WIFI=0");
    }
    uint32_t last_print = 0, last_snapshot = 0, last_lag_log = 0;

    while (true)
    {
#if USE_SORTER_ENGINE
        pollControls();
        handleSerialCommands();
#endif
        const uint32_t t0 = millis();
        stationUpdate(stations[0]);
        const uint32_t t1 = millis();
#if USE_SORTER_ENGINE
        pollControls();
#endif
        stationUpdate(stations[1]);
        const uint32_t t2 = millis();

        if (t1 - t0 >= 40 && t1 - last_lag_log >= 2000)
        {
            last_lag_log = t1;
            printf("[LOG-LAG] TRAM1 chiem CPU %lu ms (sensor_ok=%d)\n",
                   (unsigned long)(t1 - t0), stations[0].sensor_ok ? 1 : 0);
        }
        if (t2 - t1 >= 40 && t2 - last_lag_log >= 2000)
        {
            last_lag_log = t2;
            printf("[LOG-LAG] TRAM2 chiem CPU %lu ms (sensor_ok=%d)\n",
                   (unsigned long)(t2 - t1), stations[1].sensor_ok ? 1 : 0);
        }

        uint32_t now = millis();
        if (now - last_print >= PRINT_PERIOD_MS)
        {
            last_print = now;
            printStatus();
        }
        if (network_enabled)
        {
            runCommands();
            runConfigs();
        }
#if USE_SORTER_ENGINE
        pollControls();
        if (!beltSpeedRunning())
            belt_speed.on_belt_stopped();
#endif
        if (network_enabled && now - last_snapshot >= 100)
        {
            last_snapshot = now;
            const auto snapshot = makeSnapshot();
            queue_try_add(&snapshot_queue, &snapshot);
        }
    }
}
