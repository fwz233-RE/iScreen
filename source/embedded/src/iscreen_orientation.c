#include "iscreen_orientation.h"

#include <math.h>

static float dot(iscreen_vec3_t a, iscreen_vec3_t b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

static iscreen_vec3_t unit(iscreen_vec3_t v)
{
    const float scale = 1.0f / sqrtf(dot(v, v));
    return (iscreen_vec3_t){v.x * scale, v.y * scale, v.z * scale};
}

bool iscreen_orientation_update(iscreen_orientation_t *state, iscreen_vec3_t accel,
                                iscreen_vec3_t gyro, float seconds, float *degrees)
{
    const float accel_squared = dot(accel, accel);
    const bool trusted = accel_squared >= 0.8f * 0.8f && accel_squared <= 1.2f * 1.2f;

    if (!state->initialized || seconds > 0.12f) {
        if (!trusted) {
            state->initialized = false;
            state->observable = false;
            return false;
        }
        state->up = unit(accel);
        state->initialized = true;
    } else {
        // In the rotating device frame, a fixed world vector moves by up × omega.
        const iscreen_vec3_t up = state->up;
        const iscreen_vec3_t rate = {
            up.y * gyro.z - up.z * gyro.y,
            up.z * gyro.x - up.x * gyro.z,
            up.x * gyro.y - up.y * gyro.x,
        };
        iscreen_vec3_t estimate = unit((iscreen_vec3_t){
            up.x + seconds * rate.x,
            up.y + seconds * rate.y,
            up.z + seconds * rate.z,
        });
        if (trusted) {
            const iscreen_vec3_t measured = unit(accel);
            if (dot(estimate, measured) < -0.98f) {
                estimate = measured;
            } else {
                const float weight = seconds / (0.25f + seconds);
                estimate = unit((iscreen_vec3_t){
                    estimate.x + weight * (measured.x - estimate.x),
                    estimate.y + weight * (measured.y - estimate.y),
                    estimate.z + weight * (measured.z - estimate.z),
                });
            }
        }
        state->up = estimate;
    }

    // Near horizontal, even a small motion can dominate the in-plane projection.
    const float min_projection = state->observable ? 0.15f : 0.24f;
    const float projection = state->up.x * state->up.x + state->up.y * state->up.y;
    state->observable = projection >= min_projection * min_projection;
    if (state->observable) {
        *degrees = atan2f(state->up.x, -state->up.y) * 57.2957795f;
    }
    return state->observable;
}
