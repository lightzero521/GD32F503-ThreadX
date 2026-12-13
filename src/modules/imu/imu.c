#include "imu.h"

#include <math.h>
#include <stdbool.h>

#include "board_config.h"
#include "console.h"
#include "lzport/gpio.h"
#include "lzport/spi.h"
#include "st/lsm6ds3tr-c_reg.h"
#include "tx_api.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define IMU_SAMPLE_HZ 50U
#define IMU_SAMPLE_PERIOD_MS (1000U / IMU_SAMPLE_HZ)
#define IMU_TEMP_PERIOD_MS 1000U
#define IMU_GYRO_BIAS_MS 1000U
#define IMU_ACCEL_GATE_MG 250 /* | |a| - 1000 | above this -> trust gyro more */
#define RAD2DEG (float)(180.0 / M_PI)

static TX_THREAD imu_thread;
static uint32_t imu_thread_stack[256];
static TX_MUTEX imu_lock;
static stmdev_ctx_t imu_ctx;

static imu_axis_t axis_map[3] = {IMU_AXIS_X, IMU_AXIS_Y, IMU_AXIS_Z};
static imu_axis_t tilt_axis = IMU_AXIS_X;
static int16_t accel_bias_mg[3];
static int16_t gyro_bias_mdps[3];
static float tilt_offset_deg;
static float tilt_scale = 1.0f;
static float comp_tau_s = 1.0f;

static bool imu_ready;
static imu_raw_t imu_raw;
static imu_angles_t imu_angles;
static float imu_tilt_deg;
static float imu_temp_c;

static float fused_deg[3];
static bool fused_init;

static void imu_cs(lzport_gpio_level level)
{
    lzport_gpio_write((lzport_gpio_port)BOARD_IMU_CS_PORT, (lzport_gpio_pin)BOARD_IMU_CS_PIN, level);
}

static int imu_spi_xfer(uint8_t command, const uint8_t *tx, uint8_t *rx, uint16_t len)
{
    lzport_status status;

    imu_cs(LZPORT_GPIO_LOW);
    status = lzport_spi_xfer(BOARD_IMU_SPI_HW_INST, &command, 0, 1U);
    if (status == LZPORT_OK && len != 0U)
        status = lzport_spi_xfer(BOARD_IMU_SPI_HW_INST, tx, rx, len);
    imu_cs(LZPORT_GPIO_HIGH);
    return status == LZPORT_OK ? 0 : -1;
}

static int32_t imu_spi_write(void *handle, uint8_t reg, const uint8_t *data, uint16_t len)
{
    (void)handle;
    return imu_spi_xfer(reg, data, 0, len);
}

static int32_t imu_spi_read(void *handle, uint8_t reg, uint8_t *data, uint16_t len)
{
    (void)handle;
    return imu_spi_xfer((uint8_t)(reg | 0x80U), 0, data, len);
}

static void imu_mdelay(uint32_t millisec)
{
    if (millisec != 0U)
        tx_thread_sleep(millisec);
}

static int16_t xl_raw_to_mg(int16_t raw)
{
    return (int16_t)(((int32_t)raw * 61) / 1000);
}

static int16_t gy_raw_to_mdps(int16_t raw)
{
    return (int16_t)(((int32_t)raw * 875) / 100);
}

static int axis_base(imu_axis_t a)
{
    return (int)a % 3;
}

static int axis_sign(imu_axis_t a)
{
    return ((int)a >= 3) ? -1 : 1;
}

static int remap_ok(imu_axis_t x, imu_axis_t y, imu_axis_t z)
{
    int bx = axis_base(x);
    int by = axis_base(y);
    int bz = axis_base(z);
    return (bx != by) && (bx != bz) && (by != bz);
}

static void apply_axis_remap(const int16_t in[3], int16_t out[3])
{
    const int16_t src[3] = {in[0], in[1], in[2]};
    imu_axis_t map[3];

    (void)tx_mutex_get(&imu_lock, TX_WAIT_FOREVER);
    map[0] = axis_map[0];
    map[1] = axis_map[1];
    map[2] = axis_map[2];
    (void)tx_mutex_put(&imu_lock);

    out[0] = (int16_t)(axis_sign(map[0]) * src[axis_base(map[0])]);
    out[1] = (int16_t)(axis_sign(map[1]) * src[axis_base(map[1])]);
    out[2] = (int16_t)(axis_sign(map[2]) * src[axis_base(map[2])]);
}

static float clampf(float v, float lo, float hi)
{
    if (v < lo)
        return lo;
    if (v > hi)
        return hi;
    return v;
}

/* Elevation of body axis i vs horizontal: 0 deg = level, +/-90 = vertical. */
static void accel_elevations_deg(const int16_t a_mg[3], float out_deg[3])
{
    float ax = (float)a_mg[0];
    float ay = (float)a_mg[1];
    float az = (float)a_mg[2];
    float norm = sqrtf(ax * ax + ay * ay + az * az);

    if (norm < 1.0f) {
        out_deg[0] = out_deg[1] = out_deg[2] = 0.0f;
        return;
    }
    out_deg[0] = asinf(clampf(ax / norm, -1.0f, 1.0f)) * RAD2DEG;
    out_deg[1] = asinf(clampf(ay / norm, -1.0f, 1.0f)) * RAD2DEG;
    out_deg[2] = asinf(clampf(az / norm, -1.0f, 1.0f)) * RAD2DEG;
}

/*
 * Gyro rate that tips each elevation (small-angle / tracker approximation):
 *   elev_x changes mainly with -gy, elev_y with +gx, elev_z with tip in XY (~0 here).
 */
static void tip_rates_dps(const int16_t g_mdps[3], float out_dps[3])
{
    out_dps[0] = -(float)g_mdps[1] * 0.001f;
    out_dps[1] = (float)g_mdps[0] * 0.001f;
    out_dps[2] = 0.0f;
}

static float comp_alpha(float tau_s, float dt_s)
{
    if (!(tau_s > 0.0f) || !(dt_s > 0.0f))
        return 0.0f;
    return tau_s / (tau_s + dt_s);
}

static void complementary_update(float fused[3], const float accel_deg[3], const float rate_dps[3], float alpha,
                                 float dt_s, int accel_ok)
{
    int i;

    for (i = 0; i < 3; ++i) {
        float pred = fused[i] + rate_dps[i] * dt_s;
        if (accel_ok)
            fused[i] = alpha * pred + (1.0f - alpha) * accel_deg[i];
        else
            fused[i] = pred;
    }
}

static float pick_axis_angle(const float ang[3], imu_axis_t axis)
{
    return (float)axis_sign(axis) * ang[axis_base(axis)];
}

static int imu_bus_open(void)
{
    const lzport_spi_config spi_cfg = {
        .max_hz = BOARD_IMU_SPI_MAX_HZ,
        .mode = LZPORT_SPI_MODE_3,
        .sck = {(lzport_gpio_port)BOARD_IMU_SPI_SCK_PORT, (lzport_gpio_pin)BOARD_IMU_SPI_SCK_PIN,
                (lzport_gpio_af)BOARD_IMU_SPI_AF},
        .miso = {(lzport_gpio_port)BOARD_IMU_SPI_MISO_PORT, (lzport_gpio_pin)BOARD_IMU_SPI_MISO_PIN,
                 (lzport_gpio_af)BOARD_IMU_SPI_AF},
        .mosi = {(lzport_gpio_port)BOARD_IMU_SPI_MOSI_PORT, (lzport_gpio_pin)BOARD_IMU_SPI_MOSI_PIN,
                 (lzport_gpio_af)BOARD_IMU_SPI_AF},
    };

    lzport_gpio_mode_output((lzport_gpio_port)BOARD_IMU_CS_PORT, (lzport_gpio_pin)BOARD_IMU_CS_PIN,
                            LZPORT_GPIO_SPEED_HIGH, LZPORT_GPIO_PUSH_PULL);
    imu_cs(LZPORT_GPIO_HIGH);
    return lzport_spi_init(BOARD_IMU_SPI_HW_INST, &spi_cfg) == LZPORT_OK ? 0 : -1;
}

static int imu_chip_init(void)
{
    uint8_t who = 0U;
    uint8_t rst = 1U;
    uint32_t waited = 0U;

    imu_mdelay(15);
    if (lsm6ds3tr_c_device_id_get(&imu_ctx, &who) != 0 || who != LSM6DS3TR_C_ID) {
        (void)console_print("imu: whoami 0x%x (expect 0x%x)\r\n", who, LSM6DS3TR_C_ID);
        return -1;
    }
    if (lsm6ds3tr_c_reset_set(&imu_ctx, PROPERTY_ENABLE) != 0)
        return -1;
    do {
        imu_mdelay(1);
        waited += 1U;
        if (lsm6ds3tr_c_reset_get(&imu_ctx, &rst) != 0)
            return -1;
    } while (rst != 0U && waited < 100U);
    if (rst != 0U)
        return -1;
    if (lsm6ds3tr_c_i2c_interface_set(&imu_ctx, LSM6DS3TR_C_I2C_DISABLE) != 0)
        return -1;
    if (lsm6ds3tr_c_block_data_update_set(&imu_ctx, PROPERTY_ENABLE) != 0)
        return -1;
    if (lsm6ds3tr_c_xl_full_scale_set(&imu_ctx, LSM6DS3TR_C_2g) != 0)
        return -1;
    if (lsm6ds3tr_c_gy_full_scale_set(&imu_ctx, LSM6DS3TR_C_250dps) != 0)
        return -1;
    if (lsm6ds3tr_c_xl_data_rate_set(&imu_ctx, LSM6DS3TR_C_XL_ODR_52Hz) != 0)
        return -1;
    if (lsm6ds3tr_c_gy_data_rate_set(&imu_ctx, LSM6DS3TR_C_GY_ODR_52Hz) != 0)
        return -1;
    (void)console_print("imu: LSM6DS3TR-C ready, tilt+comp @ %u Hz\r\n", IMU_SAMPLE_HZ);
    return 0;
}

static void capture_gyro_bias(void)
{
    int32_t sum[3] = {0, 0, 0};
    uint32_t n = 0U;
    uint32_t elapsed = 0U;
    int16_t gyr_raw[3];
    int16_t gyr_body[3];

    while (elapsed < IMU_GYRO_BIAS_MS) {
        if (lsm6ds3tr_c_angular_rate_raw_get(&imu_ctx, gyr_raw) == 0) {
            int16_t gyr_mdps[3] = {gy_raw_to_mdps(gyr_raw[0]), gy_raw_to_mdps(gyr_raw[1]),
                                   gy_raw_to_mdps(gyr_raw[2])};
            apply_axis_remap(gyr_mdps, gyr_body);
            sum[0] += gyr_body[0];
            sum[1] += gyr_body[1];
            sum[2] += gyr_body[2];
            ++n;
        }
        tx_thread_sleep(IMU_SAMPLE_PERIOD_MS);
        elapsed += IMU_SAMPLE_PERIOD_MS;
    }
    if (n != 0U) {
        (void)tx_mutex_get(&imu_lock, TX_WAIT_FOREVER);
        gyro_bias_mdps[0] = (int16_t)(sum[0] / (int32_t)n);
        gyro_bias_mdps[1] = (int16_t)(sum[1] / (int32_t)n);
        gyro_bias_mdps[2] = (int16_t)(sum[2] / (int32_t)n);
        (void)tx_mutex_put(&imu_lock);
        (void)console_print("imu: gyro bias %d %d %d mdps\r\n", (int)gyro_bias_mdps[0], (int)gyro_bias_mdps[1],
                            (int)gyro_bias_mdps[2]);
    }
}

static void imu_publish(const imu_raw_t *raw, const imu_angles_t *ang, float tilt_deg, int have_temp, float temp_c)
{
    (void)tx_mutex_get(&imu_lock, TX_WAIT_FOREVER);
    imu_raw = *raw;
    imu_angles = *ang;
    imu_tilt_deg = tilt_deg;
    if (have_temp)
        imu_temp_c = temp_c;
    imu_ready = true;
    (void)tx_mutex_put(&imu_lock);
}

static void imu_thread_entry(ULONG arg)
{
    const float dt_s = 1.0f / (float)IMU_SAMPLE_HZ;
    int16_t acc_raw[3];
    int16_t gyr_raw[3];
    int16_t acc_body[3];
    int16_t gyr_body[3];
    int16_t temp_raw = 0;
    uint32_t temp_age_ms = IMU_TEMP_PERIOD_MS;
    float temp_c = 0.0f;
    float accel_deg[3];
    float rate_dps[3];
    imu_raw_t raw;
    imu_angles_t ang;

    (void)arg;
    imu_ctx.write_reg = imu_spi_write;
    imu_ctx.read_reg = imu_spi_read;
    imu_ctx.mdelay = imu_mdelay;
    imu_ctx.handle = 0;

    if (imu_bus_open() != 0) {
        (void)console_puts("imu: spi open failed");
        return;
    }
    while (imu_chip_init() != 0) {
        (void)console_puts("imu: init failed, retry");
        tx_thread_sleep(1000);
    }

    (void)console_puts("imu: hold still, capturing gyro bias");
    capture_gyro_bias();

    for (;;) {
        if (lsm6ds3tr_c_acceleration_raw_get(&imu_ctx, acc_raw) == 0 &&
            lsm6ds3tr_c_angular_rate_raw_get(&imu_ctx, gyr_raw) == 0) {
            int16_t acc_mg[3] = {xl_raw_to_mg(acc_raw[0]), xl_raw_to_mg(acc_raw[1]), xl_raw_to_mg(acc_raw[2])};
            int16_t gyr_mdps[3] = {gy_raw_to_mdps(gyr_raw[0]), gy_raw_to_mdps(gyr_raw[1]),
                                   gy_raw_to_mdps(gyr_raw[2])};
            float tau;
            float alpha;
            imu_axis_t axis;
            float offset;
            float scale;
            float amag;
            int accel_ok;
            float tilt;

            apply_axis_remap(acc_mg, acc_body);
            apply_axis_remap(gyr_mdps, gyr_body);

            (void)tx_mutex_get(&imu_lock, TX_WAIT_FOREVER);
            acc_body[0] = (int16_t)(acc_body[0] - accel_bias_mg[0]);
            acc_body[1] = (int16_t)(acc_body[1] - accel_bias_mg[1]);
            acc_body[2] = (int16_t)(acc_body[2] - accel_bias_mg[2]);
            gyr_body[0] = (int16_t)(gyr_body[0] - gyro_bias_mdps[0]);
            gyr_body[1] = (int16_t)(gyr_body[1] - gyro_bias_mdps[1]);
            gyr_body[2] = (int16_t)(gyr_body[2] - gyro_bias_mdps[2]);
            tau = comp_tau_s;
            axis = tilt_axis;
            offset = tilt_offset_deg;
            scale = tilt_scale;
            (void)tx_mutex_put(&imu_lock);

            raw.ax_mg = acc_body[0];
            raw.ay_mg = acc_body[1];
            raw.az_mg = acc_body[2];
            raw.gx_mdps = gyr_body[0];
            raw.gy_mdps = gyr_body[1];
            raw.gz_mdps = gyr_body[2];

            accel_elevations_deg(acc_body, accel_deg);
            tip_rates_dps(gyr_body, rate_dps);
            alpha = comp_alpha(tau, dt_s);

            amag = sqrtf((float)acc_body[0] * (float)acc_body[0] + (float)acc_body[1] * (float)acc_body[1] +
                         (float)acc_body[2] * (float)acc_body[2]);
            /* Gate linear accel / shock: |a| should stay near 1 g when still. */
            accel_ok = (amag > (1000.0f - (float)IMU_ACCEL_GATE_MG) && amag < (1000.0f + (float)IMU_ACCEL_GATE_MG));

            if (!fused_init) {
                fused_deg[0] = accel_deg[0];
                fused_deg[1] = accel_deg[1];
                fused_deg[2] = accel_deg[2];
                fused_init = true;
            } else {
                complementary_update(fused_deg, accel_deg, rate_dps, alpha, dt_s, accel_ok);
            }

            ang.x_deg = fused_deg[0];
            ang.y_deg = fused_deg[1];
            ang.z_deg = fused_deg[2];
            tilt = scale * (pick_axis_angle(fused_deg, axis) - offset);

            temp_age_ms += IMU_SAMPLE_PERIOD_MS;
            if (temp_age_ms >= IMU_TEMP_PERIOD_MS) {
                if (lsm6ds3tr_c_temperature_raw_get(&imu_ctx, &temp_raw) == 0) {
                    temp_c = lsm6ds3tr_c_from_lsb_to_celsius(temp_raw);
                    temp_age_ms = 0U;
                    imu_publish(&raw, &ang, tilt, 1, temp_c);
                    (void)console_print("imu xyz %d %d %d tilt %d temp %d C\r\n", (int)ang.x_deg, (int)ang.y_deg,
                                        (int)ang.z_deg, (int)tilt, (int)temp_c);
                } else {
                    imu_publish(&raw, &ang, tilt, 0, 0.0f);
                }
            } else {
                imu_publish(&raw, &ang, tilt, 0, 0.0f);
            }
        } else {
            (void)console_puts("imu: read failed");
        }
        tx_thread_sleep(IMU_SAMPLE_PERIOD_MS);
    }
}

int imu_module_start(void)
{
    if (tx_mutex_create(&imu_lock, "imu", TX_INHERIT) != TX_SUCCESS)
        return -1;
    if (tx_thread_create(&imu_thread, "imu", imu_thread_entry, 0, imu_thread_stack, sizeof(imu_thread_stack), 10, 10,
                         TX_NO_TIME_SLICE, TX_AUTO_START) != TX_SUCCESS)
        return -1;
    return 0;
}

int imu_read_raw(imu_raw_t *out)
{
    if (out == 0)
        return -1;
    (void)tx_mutex_get(&imu_lock, TX_WAIT_FOREVER);
    if (!imu_ready) {
        (void)tx_mutex_put(&imu_lock);
        return -1;
    }
    *out = imu_raw;
    (void)tx_mutex_put(&imu_lock);
    return 0;
}

int imu_read_angles(imu_angles_t *out)
{
    if (out == 0)
        return -1;
    (void)tx_mutex_get(&imu_lock, TX_WAIT_FOREVER);
    if (!imu_ready) {
        (void)tx_mutex_put(&imu_lock);
        return -1;
    }
    *out = imu_angles;
    (void)tx_mutex_put(&imu_lock);
    return 0;
}

int imu_read_tilt_deg(float *tilt_deg)
{
    if (tilt_deg == 0)
        return -1;
    (void)tx_mutex_get(&imu_lock, TX_WAIT_FOREVER);
    if (!imu_ready) {
        (void)tx_mutex_put(&imu_lock);
        return -1;
    }
    *tilt_deg = imu_tilt_deg;
    (void)tx_mutex_put(&imu_lock);
    return 0;
}

int imu_read_temp_c(float *temp_c)
{
    if (temp_c == 0)
        return -1;
    (void)tx_mutex_get(&imu_lock, TX_WAIT_FOREVER);
    if (!imu_ready) {
        (void)tx_mutex_put(&imu_lock);
        return -1;
    }
    *temp_c = imu_temp_c;
    (void)tx_mutex_put(&imu_lock);
    return 0;
}

int imu_config_axis_remap(imu_axis_t x, imu_axis_t y, imu_axis_t z)
{
    if (!remap_ok(x, y, z))
        return -1;
    (void)tx_mutex_get(&imu_lock, TX_WAIT_FOREVER);
    axis_map[0] = x;
    axis_map[1] = y;
    axis_map[2] = z;
    (void)tx_mutex_put(&imu_lock);
    return 0;
}

int imu_config_tilt_axis(imu_axis_t axis)
{
    (void)tx_mutex_get(&imu_lock, TX_WAIT_FOREVER);
    tilt_axis = axis;
    (void)tx_mutex_put(&imu_lock);
    return 0;
}

int imu_config_comp_tau(float tau_s)
{
    if (!(tau_s > 0.05f) || !(tau_s < 20.0f))
        return -1;
    (void)tx_mutex_get(&imu_lock, TX_WAIT_FOREVER);
    comp_tau_s = tau_s;
    (void)tx_mutex_put(&imu_lock);
    return 0;
}

int imu_cal_set_bias_mg(int16_t bx_mg, int16_t by_mg, int16_t bz_mg)
{
    (void)tx_mutex_get(&imu_lock, TX_WAIT_FOREVER);
    accel_bias_mg[0] = bx_mg;
    accel_bias_mg[1] = by_mg;
    accel_bias_mg[2] = bz_mg;
    (void)tx_mutex_put(&imu_lock);
    return 0;
}

int imu_cal_set_gyro_bias_mdps(int16_t bx, int16_t by, int16_t bz)
{
    (void)tx_mutex_get(&imu_lock, TX_WAIT_FOREVER);
    gyro_bias_mdps[0] = bx;
    gyro_bias_mdps[1] = by;
    gyro_bias_mdps[2] = bz;
    (void)tx_mutex_put(&imu_lock);
    return 0;
}

int imu_cal_set_tilt(float offset_deg, float scale)
{
    if (!(scale > 0.0f))
        return -1;
    (void)tx_mutex_get(&imu_lock, TX_WAIT_FOREVER);
    tilt_offset_deg = offset_deg;
    tilt_scale = scale;
    (void)tx_mutex_put(&imu_lock);
    return 0;
}
