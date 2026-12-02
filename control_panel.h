#pragma once

#include <stdio.h>
#include "pico/stdlib.h"
#include "hardware/gpio.h"
#include "sorter_fsm.h"

// ======================= CAU HINH NUT NHAN & RELAY =======================
#define START_PIN 19 // Nut START: tiep diem NO noi GND (nhan = 0V, nha = 3.3V)
#define STOP_PIN 20  // Nut STOP : tiep diem NC noi GND (binh thuong = 0V, nhan/ho = 3.3V)
#define ESTOP_PIN 21 // Nut E-STOP phu: tiep diem NO noi GND (binh thuong = 1, nhan = 0V)
#define RELAY_PIN 26 // Chan IN module relay 1 kenh (dau cap tiep diem COM - NO)

#define ESTOP_ACTIVE_LOW 1   // 1: GP21 noi tiep diem NO cua E-STOP
#define RELAY_ACTIVE_LEVEL 1 // 1: Active-HIGH (3.3V = hut dong NO -> CHAY; 0V = nha ho NO -> DUNG)
#define IGNORE_BUTTONS 0     // 0: Bat nut nhan vat ly
#define AUTO_START_ON_BOOT 0 // 0: Moi cap dien he thong dung o IDLE, cho bam START
#define START_DEBOUNCE_MS 30 // Loc nhieu EMI dong co 24V cho nut START (ms)

namespace control_panel
{

    static volatile bool g_irq_stop_latched = false;
    static volatile bool g_start_pressing = false;
    static volatile bool g_start_consumed = false;
    static volatile bool g_start_valid_pulse = false;
    static volatile uint32_t g_start_fall_ms = 0;
    static volatile uint32_t g_last_start_ok = 0;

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

    static inline void syncRelay(const sorter_core::SystemFsm &fsm)
    {
        static int last_level = -1;
        const bool run = (fsm.state() == sorter_core::SystemState::Running) &&
                         !stopOpen() && !estopTriggered();
        const int level = run ? RELAY_ACTIVE_LEVEL : !RELAY_ACTIVE_LEVEL;
        gpio_put(RELAY_PIN, level);
        if (level != last_level)
        {
            last_level = level;
            printf("[RELAY] GP%u=%d (%s)\n", (unsigned)RELAY_PIN, level,
                   run ? "RUN: 3.3V hut relay -> NO dong" : "STOP: 0V nha relay -> NO ho");
        }
    }

    // Ngat phan cung GPIO: cat relay ngay trong < 1us khi bam STOP / E-STOP
    static void gpioIrqHandler(uint gpio, uint32_t events)
    {
        const uint32_t now = nowMs();

        if (gpio == STOP_PIN || gpio == ESTOP_PIN)
        {
            if (stopOpen() || estopTriggered())
            {
                gpio_put(RELAY_PIN, !RELAY_ACTIVE_LEVEL); // Cat dien relay tuc thi (0V)
                g_irq_stop_latched = true;
                g_start_pressing = false;
                g_start_valid_pulse = false;
                g_start_consumed = true;
            }
            return;
        }

        if (gpio == START_PIN)
        {
            if ((events & GPIO_IRQ_EDGE_FALL) && !gpio_get(START_PIN))
            {
                if (!g_start_pressing && (now - g_last_start_ok >= START_DEBOUNCE_MS))
                {
                    g_start_pressing = true;
                    g_start_consumed = false;
                    g_start_fall_ms = now;
                }
            }
            if ((events & GPIO_IRQ_EDGE_RISE) && gpio_get(START_PIN))
            {
                if (g_start_pressing)
                {
                    if (!g_start_consumed && (now - g_start_fall_ms >= START_DEBOUNCE_MS))
                    {
                        g_start_valid_pulse = true;
                        g_start_consumed = true;
                        g_last_start_ok = now;
                    }
                    g_start_pressing = false;
                }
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
    static inline void update(sorter_core::SystemFsm &fsm, bool &sorting_enabled, StopCleanupFn on_stop_cleanup)
    {
        static bool last_estop = false, last_stop = false;
        const uint32_t now = nowMs();

        const bool estop = estopTriggered();
        const bool stop = stopOpen();
        const bool stop_latched = g_irq_stop_latched;
        g_irq_stop_latched = false;

        if (estop != last_estop || stop != last_stop)
        {
            printf("[CONTROL] STOP=%s E-STOP=%s\n", stop ? "OPEN" : "OK", estop ? "ACTIVE" : "OK");
            last_estop = estop;
            last_stop = stop;
        }

        fsm.update_inputs(stop || stop_latched, estop);

        if (stop_latched || estop || stop)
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

        bool trigger_start = false;
        if (g_start_valid_pulse)
        {
            g_start_valid_pulse = false;
            trigger_start = true;
        }
        else if (g_start_pressing && !g_start_consumed && !gpio_get(START_PIN))
        {
            if (now - g_start_fall_ms >= START_DEBOUNCE_MS)
            {
                g_start_consumed = true;
                g_last_start_ok = now;
                trigger_start = true;
            }
        }

        if (trigger_start)
        {
            printf("[CONTROL] GP%u(START)=0 (NHAN)\n", (unsigned)START_PIN);
            if (!estop && !stop)
            {
                if (fsm.state() == sorter_core::SystemState::Estop)
                {
                    fsm.request_reset(true);
                }
                else
                {
                    fsm.request_start();
                }
                sorting_enabled = (fsm.state() == sorter_core::SystemState::Running);
                printf("[CONTROL] START: %s\n", sorting_enabled ? "RUN" : "RESET / IDLE");
            }
            else
            {
                printf("[CONTROL] START blocked: %s\n", blockReason(fsm));
            }
        }

        syncRelay(fsm);
    }

} // namespace control_panel