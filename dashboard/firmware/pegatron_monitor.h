#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "pico/util/queue.h"

#ifdef __cplusplus
extern "C" {
#endif

// The monitor never touches GPIO. It validates MQTT commands and hands them to
// the control core through a queue; the control core executes and answers.
typedef enum { PEGATRON_IDLE, PEGATRON_SORTING, PEGATRON_MAINTENANCE, PEGATRON_FAULT } pegatron_mode;
typedef enum { PEGATRON_ENABLE, PEGATRON_PAUSE, PEGATRON_TEST, PEGATRON_CALIBRATE, PEGATRON_SET_REFERENCE } pegatron_action;
typedef struct {
    pegatron_action action;
    uint8_t station;           // 1 or 2 for TEST/CALIBRATE/SET_REFERENCE, else 0.
    uint16_t reference_mm_x10; // Used by SET_REFERENCE (tenths of mm).
    char request_id[65];
} pegatron_command;
typedef struct {
    char request_id[65];
    bool executed;
    pegatron_mode mode;        // Mode read back after executing.
    char reason[24];           // "OK" when executed.
} pegatron_ack;
typedef enum { PEGATRON_UNKNOWN, PEGATRON_FALSE, PEGATRON_TRUE } pegatron_flag;
typedef enum {
    PEGATRON_SPEED_STOPPED = 0,
    PEGATRON_SPEED_WAITING = 1,
    PEGATRON_SPEED_TOF_LM393 = 2,
    PEGATRON_SPEED_TOF_PAIR = 3
} pegatron_speed_source;

typedef struct {
    uint16_t l_min_mm_x10;
    uint16_t l_max_mm_x10;
    uint16_t m_min_mm_x10;
    uint16_t m_max_mm_x10;
    uint16_t s1_on_ms;
    uint16_t s2_on_ms;
    uint16_t min_off_ms;
    bool known;
} pegatron_station_config;

typedef struct {
    bool ok;
    char reason[24];
    pegatron_station_config config;
} pegatron_config_ack;

typedef struct {
    bool speed_known;
    int32_t speed_mm_s_x10;
    bool last_known;
    int32_t last_mm_s_x10;
    bool calibrated;
    pegatron_speed_source source;
    uint16_t distance_mm;
    uint16_t effective_lm_mm_x10;
    uint32_t sample_count;
} pegatron_belt_speed;

typedef struct {
    bool height_known;
    int16_t height_mm;
    bool distance_known;
    uint16_t distance_mm;
    bool sample_valid;
    pegatron_flag home;
    uint32_t push_count;
    bool reference_known;
    int16_t reference_mm;
    uint32_t calib_seq;
} pegatron_station;

typedef struct {
    pegatron_mode mode;
    pegatron_flag estop;
    bool home_timeout[2];
    bool tof_unavailable[2];
    pegatron_station station[2];
    // NULL means allowed. Otherwise a static reason string.
    // Order: ENABLE, PAUSE, TEST 1/2, CALIBRATE 1/2, SET_REFERENCE 1/2.
    const char *deny[8];
    bool tray_confirmed[3];    // S, M, L. True only for a commissioned sensor.
    uint32_t tray_count[3];
    pegatron_belt_speed belt;
    pegatron_station_config config;
} pegatron_snapshot;

typedef struct {
    const char *device_id;     // 1–48 ASCII letters, numbers, underscores or hyphens.
    const char *ssid;
    const char *wifi_password;
    const char *broker_ipv4;
    const char *mqtt_user;
    const char *mqtt_password;
    uint16_t mqtt_port;
    uint64_t wifi_profile_id;
    queue_t *commands;         // pegatron_command, monitor -> control core.
    queue_t *acks;             // pegatron_ack, control core -> monitor.
    queue_t *configs;          // pegatron_station_config, monitor -> control core (optional).
    queue_t *config_acks;      // pegatron_config_ack, control core -> monitor (optional).
} pegatron_settings;

// Settings strings must outlive the monitor. Call once on the network core.
bool pegatron_monitor_init(const pegatron_settings *settings);

// Call on the same network core, never from an ISR. Pass a coherent snapshot
// copied from the existing control loop. Set changed for mode/config changes.
void pegatron_monitor_tick(const pegatron_snapshot *snapshot, bool changed);

#ifdef __cplusplus
}
#endif

