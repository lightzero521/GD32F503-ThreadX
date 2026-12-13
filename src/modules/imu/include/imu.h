#ifndef MODULES_IMU_H
#define MODULES_IMU_H

#include <stdint.h>

/*
 * Single-axis tracker IMU: gravity tilt on body X/Y/Z + complementary filter.
 *
 * Caveats (community / ST AN5551, TE fusion notes):
 * - Accel alone is wrong under linear accel / vibration; gyro helps short-term.
 * - Tune by time-constant tau (not raw alpha); steady error ~ tau * gyro_bias.
 * - Subtract gyro bias at rest; gate accel when |a| far from 1 g.
 * - Mount rigidly; calibrate bias/scale on the mechanical fixture.
 */

/* Chip -> body remap: body X/Y/Z <- chip +/-X/Y/Z. */
typedef enum {
    IMU_AXIS_X = 0,
    IMU_AXIS_Y = 1,
    IMU_AXIS_Z = 2,
    IMU_AXIS_NX = 3,
    IMU_AXIS_NY = 4,
    IMU_AXIS_NZ = 5
} imu_axis_t;

typedef struct {
    int16_t ax_mg;
    int16_t ay_mg;
    int16_t az_mg;
    int16_t gx_mdps;
    int16_t gy_mdps;
    int16_t gz_mdps;
} imu_raw_t;

/* Elevation of each body axis vs horizontal plane (deg). 0 = axis level. */
typedef struct {
    float x_deg;
    float y_deg;
    float z_deg;
} imu_angles_t;

int imu_module_start(void);

int imu_read_raw(imu_raw_t *out);
int imu_read_angles(imu_angles_t *out);
int imu_read_tilt_deg(float *tilt_deg); /* selected tracking axis, after cal */
int imu_read_temp_c(float *temp_c);

int imu_config_axis_remap(imu_axis_t x, imu_axis_t y, imu_axis_t z);
/* Tracking channel: any of X/Y/Z/NX/NY/NZ. Default IMU_AXIS_X. */
int imu_config_tilt_axis(imu_axis_t axis);
/* Complementary filter time constant (s). Default 1.0. */
int imu_config_comp_tau(float tau_s);

int imu_cal_set_bias_mg(int16_t bx_mg, int16_t by_mg, int16_t bz_mg);
int imu_cal_set_gyro_bias_mdps(int16_t bx, int16_t by, int16_t bz);
/* tilt_out = scale * (fused_selected - offset_deg) */
int imu_cal_set_tilt(float offset_deg, float scale);

#endif
