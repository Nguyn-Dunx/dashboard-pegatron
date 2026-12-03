#pragma once

#include <stdio.h>
#include "pico/stdlib.h"
#include "hardware/gpio.h"
#include "hardware/sync.h"
#include "sorter_fsm.h"

// ======================= CAU HINH NUT NHAN & RELAY =======================
#define START_PIN 19 // Nut START: tiep diem NO noi GND (nhan = 0V, nha = 3.3V)
#define STOP_PIN 20  // Nut STOP : tiep diem NC noi GND (binh thuong = 0V, nhan/ho = 3.3V)
#define ESTOP_PIN 21 // Nut E-STOP phu: tiep diem NO noi GND (binh thuong = 1, nhan = 0V)
#define RELAY_PIN 26 // Chan IN module relay 1 kenh (dau cap tiep diem COM - NO)

#define ESTOP_ACTIVE_LOW 1           // 1: GP21 noi tiep diem NO cua E-STOP
#define RELAY_ACTIVE_LEVEL 1         // 1: Active-HIGH (3.3V = hut dong NO -> CHAY; 0V = nha ho NO -> DUNG)
#define IGNORE_BUTTONS 0             // 0: Bat nut nhan vat ly
#define AUTO_START_ON_BOOT 0         // 0: Moi cap dien he thong dung o IDLE, cho bam START
#define START_PRESS_COOLDOWN_MS 180u // Chong doi rung tiep diem nut START (ms)
#define START_RELEASE_STABLE_MS 35u  // Phai nha han >= 35ms moi cho lan nhan tiep (chong nha nut na doi)
#define STOP_RELEASE_DEBOUNCE_MS 25u // Loc doi khi nha STOP/E-STOP (tac dong cat van la 0ms tuc thi!)

namespace control_panel
{
    static volatile bool g_start_latched = false;
    static volatile bool g_start_ever_accepted = false;
    static volatile bool g_start_ever_low = false;
    static volatile uint32_t g_last_start_accept_ms = 0;
    static volatile uint32_t g_start_low_seen_ms = 0;
    static volatile bool g_start_blocked_notify = false;
    static volatile bool g_irq_stop_latched = false;
    static volatile bool g_irq_estop_latched = false;

    static inline uint32_t nowMs()
    {
        return to_ms_since_boot(get_absolute_time());
    }

    static inline bool estopTriggered()
    {
        if (IGNORE_BUTTONS)
            return false;
        return ESTOP_ACTIVE_LOW ? !gpio_get(ESTOP_PIN) : gpio_get(ESTOP_PIN);
    }

    static inline bool stopOpen()
    {
        return !IGNORE_BUTTONS && gpio_get(STOP_PIN);
    }

    static inline const char *blockReason(const sorter_core::SystemFsm &fsm)
    {
        if (estopTriggered() || fsm.state() == sorter_core::SystemState::Estop)
            return "ESTOP_ACTIVE";
        if (stopOpen())
            return "STOP_ACTIVE";
        return nullptr;
    }

    static inline void syncRelay(const sorter_core::SystemFsm &fsm, bool allow_manual_power = false)
    {
        static int last_level = -1;
        const bool manual_power = allow_manual_power && (fsm.state() == sorter_core::SystemState::Idle);
        const bool run = ((fsm.state() == sorter_core::SystemState::Running) || manual_power) &&
                         !stopOpen() && !estopTriggered();
        const int level = run ? RELAY_ACTIVE_LEVEL : !RELAY_ACTIVE_LEVEL;
        gpio_put(RELAY_PIN, level);
        if (level != last_level)
        {
            last_level = level;
            printf("[RELAY] GP%u=%d luc t=%lu ms (%s)\n", (unsigned)RELAY_PIN, level,
                   (unsigned long)nowMs(),
                   run ? (manual_power ? "TEST: 3.3V cap nguon servo -> NO dong" : "RUN: 3.3V hut relay -> NO dong")
                       : "STOP: 0V nha relay -> NO ho");
        }
    }

    // Ngat phan cung GPIO: cat relay trong <1us khi STOP/E-STOP va bat chot canh nhan START
    // ngay ca khi Core 0 dang ban khoi tao ToF / sleep_ms().
    static void gpioIrqHandler(uint gpio, uint32_t events)
    {
        if (IGNORE_BUTTONS)
            return;

        const uint32_t now = nowMs();

        if (gpio == STOP_PIN || gpio == ESTOP_PIN)
        {
            const bool stop_now = stopOpen();
            const bool estop_now = estopTriggered();
            if (stop_now || estop_now)
            {
                gpio_put(RELAY_PIN, !RELAY_ACTIVE_LEVEL); // Cat dien relay tuc thi (0V)
                if (stop_now)
                    g_irq_stop_latched = true;
                if (estop_now)
                    g_irq_estop_latched = true;
                g_start_latched = false;
            }
            return;
        }

        if (gpio == START_PIN)
        {
            const bool pressed_now = !gpio_get(START_PIN);
            if ((events & GPIO_IRQ_EDGE_FALL) && pressed_now)
            {
                if (stopOpen() || estopTriggered())
                {
                    g_start_blocked_notify = true;
                    g_start_ever_low = true;
                    g_start_low_seen_ms = now;
                    return;
                }
                const bool cooled_down =
                    !g_start_ever_accepted ||
                    (static_cast<uint32_t>(now - g_last_start_accept_ms) >= START_PRESS_COOLDOWN_MS);
                const bool cleanly_released =
                    !g_start_ever_low ||
                    (static_cast<uint32_t>(now - g_start_low_seen_ms) >= START_RELEASE_STABLE_MS);
                if (cooled_down && cleanly_released)
                {
                    g_start_latched = true;
                    g_start_ever_accepted = true;
                    g_last_start_accept_ms = now;
                }
            }
            if (pressed_now)
            {
                g_start_ever_low = true;
                g_start_low_seen_ms = now;
            }
        }
    }

    static inline void init()
    {
        const uint btn_pins[] = {START_PIN, STOP_PIN, ESTOP_PIN};
        for (const uint pin : btn_pins)
        {
            gpio_init(pin);
            gpio_set_dir(pin, GPIO_IN);
            gpio_pull_up(pin);
            gpio_set_input_hysteresis_enabled(pin, true);
        }

        // Giu GP26 = 0V (nha relay, NO ho) ngay khi moi cap nguon
        gpio_init(RELAY_PIN);
        gpio_put(RELAY_PIN, !RELAY_ACTIVE_LEVEL);
        gpio_set_dir(RELAY_PIN, GPIO_OUT);

        const uint32_t edges = GPIO_IRQ_EDGE_RISE | GPIO_IRQ_EDGE_FALL;
        gpio_set_irq_enabled_with_callback(START_PIN, edges, true, &gpioIrqHandler);
        gpio_set_irq_enabled(STOP_PIN, edges, true);
        gpio_set_irq_enabled(ESTOP_PIN, edges, true);
    }

    template <typename StopCleanupFn>
    static inline void update(sorter_core::SystemFsm &fsm, bool &sorting_enabled, StopCleanupFn on_stop_cleanup,
                              bool allow_manual_power = false)
    {
        if (IGNORE_BUTTONS)
        {
            syncRelay(fsm, allow_manual_power);
            return;
        }

        static bool stop_active = false;
        static bool estop_active = false;
        static bool stop_clearing = false;
        static bool estop_clearing = false;
        static uint32_t stop_clear_since = 0;
        static uint32_t estop_clear_since = 0;
        static bool last_logged_estop = false;
        static bool last_logged_stop = false;
        static uint32_t last_blocked_log_ms = 0;

        const uint32_t now = nowMs();

        bool irq_stop = false;
        bool irq_estop = false;
        bool start_latched = false;
        bool start_blocked = false;
        const bool start_pressed_now = !gpio_get(START_PIN);

        {
            const uint32_t irq_state = save_and_disable_interrupts();
            irq_stop = g_irq_stop_latched;
            irq_estop = g_irq_estop_latched;
            g_irq_stop_latched = false;
            g_irq_estop_latched = false;
            start_latched = g_start_latched;
            start_blocked = g_start_blocked_notify;
            g_start_blocked_notify = false;
            if (start_pressed_now)
            {
                g_start_ever_low = true;
                g_start_low_seen_ms = now;
            }
            if (!(stopOpen() || estopTriggered() || irq_stop || irq_estop))
            {
                // Chi tieu thu g_start_latched khi mach an toan STOP/E-STOP da het thoi gian chong doi nha
                if (!stop_active && !estop_active)
                    g_start_latched = false;
            }
            else
            {
                g_start_latched = false;
                start_latched = false;
            }
            restore_interrupts(irq_state);
        }

        const bool raw_estop = estopTriggered();
        const bool raw_stop = stopOpen();

        // Tac dong cat ngay lap tuc (0 ms); chi nha ve OK sau khi on dinh >= STOP_RELEASE_DEBOUNCE_MS
        if (raw_estop || irq_estop)
        {
            estop_active = true;
            estop_clearing = false;
        }
        else if (estop_active)
        {
            if (!estop_clearing)
            {
                estop_clearing = true;
                estop_clear_since = now;
            }
            else if (static_cast<uint32_t>(now - estop_clear_since) >= STOP_RELEASE_DEBOUNCE_MS)
            {
                estop_active = false;
                estop_clearing = false;
            }
        }

        if (raw_stop || irq_stop)
        {
            stop_active = true;
            stop_clearing = false;
        }
        else if (stop_active)
        {
            if (!stop_clearing)
            {
                stop_clearing = true;
                stop_clear_since = now;
            }
            else if (static_cast<uint32_t>(now - stop_clear_since) >= STOP_RELEASE_DEBOUNCE_MS)
            {
                stop_active = false;
                stop_clearing = false;
            }
        }

        if (estop_active != last_logged_estop || stop_active != last_logged_stop)
        {
            last_logged_estop = estop_active;
            last_logged_stop = stop_active;
            printf("[CONTROL] t=%lu ms | STOP=%s E-STOP=%s\n",
                   (unsigned long)now, stop_active ? "OPEN" : "OK", estop_active ? "ACTIVE" : "OK");
        }

        fsm.update_inputs(stop_active, estop_active);

        if (start_blocked && (raw_stop || raw_estop) &&
            (last_blocked_log_ms == 0 || static_cast<uint32_t>(now - last_blocked_log_ms) >= 500u))
        {
            last_blocked_log_ms = now;
            printf("[START] GP%u nhan nhung bi khoa boi %s\n",
                   (unsigned)START_PIN, raw_estop ? "E-STOP=ACTIVE" : "STOP=OPEN");
        }

        // Uu tien cao nhat: STOP hoac E-STOP tac dong la cat relay ngay lap tuc (0 ms)
        if (estop_active || stop_active)
        {
            if (fsm.state() == sorter_core::SystemState::Running)
            {
                fsm.request_stop();
            }
            sorting_enabled = false;
            syncRelay(fsm);
            on_stop_cleanup(now);
            return;
        }

        if (start_latched)
        {
            const int prev_state = static_cast<int>(fsm.state());
            // Neu he thong dang khoa do E-STOP (sau khi da nha nut) hoac Fault,
            // 1 lan bam START se mo khoa va chay ngay thay vi bat nguoi dung bam 2 lan.
            if (fsm.state() == sorter_core::SystemState::Estop ||
                fsm.state() == sorter_core::SystemState::Fault)
            {
                fsm.request_reset(true);
            }
            if (fsm.state() == sorter_core::SystemState::Idle)
            {
                fsm.request_start();
            }
            sorting_enabled = (fsm.state() == sorter_core::SystemState::Running);
            printf("[START] GP%u cham 0V luc t=%lu ms | FSM: %d -> %d (%s)\n",
                   (unsigned)START_PIN, (unsigned long)now,
                   prev_state, static_cast<int>(fsm.state()),
                   sorting_enabled ? "RUNNING" : "IDLE");
        }

        syncRelay(fsm, allow_manual_power);
    }

} // namespace control_panel