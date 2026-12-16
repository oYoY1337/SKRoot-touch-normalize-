// JoystickMotion：移植自 Misaka-Ahoge/Keyboard-and-mouse-simulate-a-touchscreen
// （dev/firmware/touch_board/JoystickMotion.h）的摇杆轨迹模型，改成纯 C、可放进 mapper。
// 固定 8 ms 采样；方向/半径目标随机变化并用非对称 smoothstep 平滑；途中叠加随机
// 角度（默认 ±12°）与半径（默认 ±5%）的慢抖动，过渡 24–72 ms。
#pragma once
#include <stdint.h>

typedef struct { uint16_t low, high; } jm_interval_t;

typedef struct {
    uint8_t joy_angle;          // 运动中角度抖动，度
    uint8_t joy_amplitude;      // 运动中半径抖动，%
    uint8_t joy_hold_angle;     // 到位后角度抖动（原版默认 0）
    uint8_t joy_hold_amplitude; // 到位后半径抖动（原版默认 0）
    jm_interval_t joy_interval;         // 20..50 ms
    jm_interval_t turn_duration;        // 50..90 ms
    jm_interval_t joy_hold_interval;    // 10..500 ms（到位后的抖动间隔）
} jm_options_t;

typedef struct { float x, y; } jm_offset_t;

typedef struct {
    jm_options_t options;
    jm_offset_t from, target;
    uint32_t changed_at, sampled_at;
    uint32_t jitter_at, next_jitter_at, random_state;
    uint32_t jitter_duration;
    float radial_from, radial_target, radial_scale;
    float angle_from, angle_target, angle_offset;
    uint16_t duration;
    uint8_t holding;
} joystick_motion_t;

void jm_default_options(jm_options_t *o);
// seed 建議給硬件隨機數；內部是 xorshift32（同原版）
void jm_begin(joystick_motion_t *j, uint32_t now, uint32_t seed, const jm_options_t *o);
void jm_aim(joystick_motion_t *j, float x, float y, uint32_t now);
// 距上次取樣 >= 8 ms 回傳 1，並更新 sampled_at
int jm_sample_due(joystick_motion_t *j, uint32_t now);
jm_offset_t jm_position(joystick_motion_t *j, uint32_t now, int sprint);
// 只套用「隨機角度 + 半徑抖動」到外部給的基準向量（用於 hand 模型軌跡上疊加擬人抖動）
jm_offset_t jm_apply_jitter(joystick_motion_t *j, uint32_t now, int at_target, float x, float y, int sprint);
