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

namespace control_panel
{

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

        static bool last_estop = false;
        static bool last_stop = false;
        static bool last_start_pressed = false;
        const uint32_t now = nowMs();

        const bool estop = estopTriggered();
        const bool stop = stopOpen();
        const bool start_pressed = !gpio_get(START_PIN); // Nhan = 0V -> true

        if (estop != last_estop || stop != last_stop)
        {
            printf("[CONTROL] t=%lu ms | STOP=%s E-STOP=%s\n",
                   (unsigned long)now, stop ? "OPEN" : "OK", estop ? "ACTIVE" : "OK");
            last_estop = estop;
            last_stop = stop;
        }

        fsm.update_inputs(stop, estop);

        // Uu tien cao nhat: STOP hoac E-STOP tac dong la cat relay ngay lap tuc (0 ms)
        if (estop || stop)
        {
            if (fsm.state() == sorter_core::SystemState::Running)
            {
                fsm.request_stop();
            }
            sorting_enabled = false;
            syncRelay(fsm);
            on_stop_cleanup(now);
            last_start_pressed = start_pressed;
            return;
        }

        // Bat canh nhan START truc tiep khong qua bo dem chong doi
        if (start_pressed && !last_start_pressed)
        {
            const int prev_state = static_cast<int>(fsm.state());
            if (fsm.state() == sorter_core::SystemState::Estop)
            {
                fsm.request_reset(true);
            }
            else
            {
                fsm.request_start();
            }
            sorting_enabled = (fsm.state() == sorter_core::SystemState::Running);
            printf("[START] GP%u cham 0V luc t=%lu ms | FSM: %d -> %d (%s)\n",
                   (unsigned)START_PIN, (unsigned long)now,
                   prev_state, static_cast<int>(fsm.state()),
                   sorting_enabled ? "RUNNING" : "IDLE");
        }

        last_start_pressed = start_pressed;
        syncRelay(fsm, allow_manual_power);
    }

} // namespace control_panel