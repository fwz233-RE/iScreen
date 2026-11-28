#ifndef ISCREEN_ORIENTATION_H
#define ISCREEN_ORIENTATION_H

#include <stdbool.h>

typedef struct {
    float x;
    float y;
    float z;
} iscreen_vec3_t;

typedef struct {
    iscreen_vec3_t up;
    bool initialized;
    bool observable;
} iscreen_orientation_t;

/* Inputs use the same right-handed frame: screen right, screen down, into the panel.
 * Accelerometer readings are in g, gyroscope readings in radians per second.
 * Returns the clockwise angle from the default UI to apparent up, when observable. */
bool iscreen_orientation_update(iscreen_orientation_t *state, iscreen_vec3_t accel,
                                iscreen_vec3_t gyro, float seconds, float *degrees);

#endif
