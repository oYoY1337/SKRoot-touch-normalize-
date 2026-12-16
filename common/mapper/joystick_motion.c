#include "joystick_motion.h"
#include <math.h>

static const uint32_t JM_JITTER_TRANSITION_MIN_MS = 24;
static const uint32_t JM_JITTER_TRANSITION_MAX_MS = 72;

void jm_default_options(jm_options_t *o)
{
    o->joy_angle = 12;
    o->joy_amplitude = 5;
    // 擬人化：到位後也持續抖——原本照 Misaka 預設是 0（方向停住不動，仍會露出 8 個離散角）。
    // 每 20–50 ms 換一次目標，角度 ±6°、半徑 ±3%，24–72 ms 平滑過去。
    o->joy_hold_angle = 6;
    o->joy_hold_amplitude = 3;
    o->joy_interval.low = 20;      o->joy_interval.high = 50;
    o->turn_duration.low = 50;     o->turn_duration.high = 90;
    o->joy_hold_interval.low = 20; o->joy_hold_interval.high = 50;
}

static uint32_t jm_next_random(joystick_motion_t *j)
{
    uint32_t s = j->random_state;
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    j->random_state = s;
    return s;
}

static uint32_t jm_random_between(joystick_motion_t *j, uint32_t low, uint32_t high)
{
    return low + jm_next_random(j) % (high - low + 1);
}

static float jm_random_signed(joystick_motion_t *j, float amplitude)
{
    float unit = (float)(jm_next_random(j) & 0xffffu) / 65535.f;
    return (unit * 2.f - 1.f) * amplitude;
}

// 生理性微颤：在轨迹上叠加 ±0.25% 半径的高频小噪声（手指不是理想曲线）
static void jm_tremor(joystick_motion_t *j, float *x, float *y)
{
    *x += jm_random_signed(j, 0.0025f);
    *y += jm_random_signed(j, 0.0025f);
}

static float jm_wrap_angle(float angle)
{
    while (angle > 3.14159265358979323846f) angle -= 6.28318530717958647692f;
    while (angle < -3.14159265358979323846f) angle += 6.28318530717958647692f;
    return angle;
}

static jm_offset_t jm_baseline(const joystick_motion_t *j, uint32_t now)
{
    const uint32_t elapsed = now - j->changed_at;
    if (elapsed >= j->duration) return j->target;
    const float t = (float)elapsed / j->duration;
    const float remaining = 1.f - t;
    // smoothstep + 0.55·t·(1−t)²：起步快、末端收得住
    const float blend = t * t * (3.f - 2.f * t) + 0.55f * t * remaining * remaining;
    jm_offset_t o;
    o.x = j->from.x + (j->target.x - j->from.x) * blend;
    o.y = j->from.y + (j->target.y - j->from.y) * blend;
    return o;
}

static void jm_update_jitter(joystick_motion_t *j, uint32_t now, int at_target)
{
    const uint8_t amplitude = at_target ? j->options.joy_hold_amplitude : j->options.joy_amplitude;
    const uint8_t angle = at_target ? j->options.joy_hold_angle : j->options.joy_angle;
    const jm_interval_t interval = at_target ? j->options.joy_hold_interval : j->options.joy_interval;
    if (j->holding != (uint8_t)at_target ||
        ((amplitude || angle) && (int32_t)(now - j->next_jitter_at) >= 0)) {
        j->holding = (uint8_t)at_target;
        j->radial_from = j->radial_scale;
        j->radial_target = jm_random_signed(j, amplitude * .01f);
        j->angle_from = j->angle_offset;
        j->angle_target = jm_random_signed(j, (float)angle * 0.01745329251994329577f);
        j->angle_target = jm_wrap_angle(j->angle_target);
        j->jitter_at = now;
        j->jitter_duration = jm_random_between(j, JM_JITTER_TRANSITION_MIN_MS, JM_JITTER_TRANSITION_MAX_MS);
        j->next_jitter_at = now + jm_random_between(j, interval.low, interval.high);
    }
    const uint32_t elapsed = now - j->jitter_at;
    if (elapsed >= j->jitter_duration) {
        j->radial_scale = j->radial_target;
        j->angle_offset = j->angle_target;
        return;
    }
    const float t = (float)elapsed / (float)j->jitter_duration;
    const float blend = t * t * (3.f - 2.f * t);
    j->radial_scale = j->radial_from + (j->radial_target - j->radial_from) * blend;
    const float delta = jm_wrap_angle(j->angle_target - j->angle_from);
    j->angle_offset = jm_wrap_angle(j->angle_from + delta * blend);
}

void jm_begin(joystick_motion_t *j, uint32_t now, uint32_t seed, const jm_options_t *o)
{
    j->options = *o;
    j->from.x = j->from.y = 0.f;
    j->target.x = j->target.y = 0.f;
    j->changed_at = j->sampled_at = now;
    j->random_state = seed ^ (now * 747796405u) ^ 0x9e3779b9u;
    if (!j->random_state) j->random_state = 0x6d2b79f5u;
    j->radial_from = j->radial_target = j->radial_scale = 0.f;
    j->angle_from = j->angle_target = j->angle_offset = 0.f;
    j->holding = 0;
    j->jitter_at = now;
    j->jitter_duration = jm_random_between(j, JM_JITTER_TRANSITION_MIN_MS, JM_JITTER_TRANSITION_MAX_MS);
    j->next_jitter_at = now + jm_random_between(j, j->options.joy_interval.low, j->options.joy_interval.high);
    j->duration = 50;
}

void jm_aim(joystick_motion_t *j, float x, float y, uint32_t now)
{
    if (x == j->target.x && y == j->target.y) return;
    j->from = jm_baseline(j, now);
    // 後側（S）優先：從前進中轉為後退時，先從 y=0 起步
    if (y > 0.f && j->from.y < 0.f) j->from.y = 0.f;
    j->duration = (uint16_t)jm_random_between(j, j->options.turn_duration.low, j->options.turn_duration.high);
    j->target.x = x;
    j->target.y = y;
    j->changed_at = now;
}

int jm_sample_due(joystick_motion_t *j, uint32_t now)
{
    if (now - j->sampled_at < 8) return 0;
    j->sampled_at = now;
    return 1;
}

jm_offset_t jm_position(joystick_motion_t *j, uint32_t now, int sprint)
{
    jm_offset_t offset = jm_baseline(j, now);
    if (offset.x == 0.f && offset.y == 0.f) return offset;
    jm_update_jitter(j, now, (uint32_t)(now - j->changed_at) >= j->duration);

    const float length = sqrtf(offset.x * offset.x + offset.y * offset.y);
    if (length <= 0.0001f) return offset;
    const float radial = 1.f + j->radial_scale;
    const float angle = j->angle_offset * (sprint ? 0.5f : 1.f);
    const float c = cosf(angle), s = sinf(angle);
    const float x = offset.x * radial;
    const float y = offset.y * radial;
    jm_offset_t out;
    out.x = x * c - y * s;
    out.y = x * s + y * c;
    jm_tremor(j, &out.x, &out.y);
    return out;
}

jm_offset_t jm_apply_jitter(joystick_motion_t *j, uint32_t now, int at_target, float x, float y, int sprint)
{
    jm_update_jitter(j, now, at_target);
    const float radial = 1.f + j->radial_scale;
    const float angle = j->angle_offset * (sprint ? 0.5f : 1.f);
    const float c = cosf(angle), s = sinf(angle);
    const float sx = x * radial;
    const float sy = y * radial;
    jm_offset_t out;
    out.x = sx * c - sy * s;
    out.y = sx * s + sy * c;
    jm_tremor(j, &out.x, &out.y);
    return out;
}
