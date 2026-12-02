#include "detector.h"
#include "board_cfg.h"
#include "icm20948.h"

/* Cada termo ao quadrado cabe em 2^30; a soma de tres cabe em uint32_t. */
static uint32_t sq(int16_t v)
{
    int32_t x = v;
    return (uint32_t)(x * x);
}

static uint32_t mag2(const int16_t v[3])
{
    return sq(v[0]) + sq(v[1]) + sq(v[2]);
}

void detector_init(detector_t *d)
{
    uint32_t a = DET_ACC_TH_G * (uint32_t)ICM_ACC_LSB_PER_G;
    /* dps -> contagens: dps * 16,4 = dps * 164 / 10 */
    uint32_t g = (DET_GYR_TH_DPS * (uint32_t)ICM_GYR_LSB_PER_DPS_X10) / 10u;
    d->acc_th2 = a * a;
    d->gyr_th2 = g * g;
    d->acc_n = (uint8_t)DET_ACC_N_SAMPLES;
    d->gyr_n = (uint8_t)DET_GYR_N_SAMPLES;
    d->acc_cnt = 0u;
    d->gyr_cnt = 0u;
}

uint8_t detector_step(detector_t *d, const int16_t acc[3], const int16_t gyr[3], uint8_t sat)
{
    /* Saturacao conta como acima do limiar de aceleracao (ver Limitacoes). */
    uint8_t a_hi = (uint8_t)((mag2(acc) > d->acc_th2) || sat);
    uint8_t g_hi = (uint8_t)(mag2(gyr) > d->gyr_th2);

    d->acc_cnt = a_hi ? (uint8_t)(d->acc_cnt + 1u) : 0u;
    d->gyr_cnt = g_hi ? (uint8_t)(d->gyr_cnt + 1u) : 0u;

    return (uint8_t)((d->acc_cnt >= d->acc_n) || (d->gyr_cnt >= d->gyr_n));
}
