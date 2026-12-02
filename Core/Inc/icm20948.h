/**
 * icm20948.h - Driver minimo do ICM-20948 por SPI (acelerometro + giroscopio).
 *
 * Configuracao aplicada (ver docs/REQUISITOS.md):
 *   acelerometro +-16 g (2048 LSB/g), giroscopio +-2000 dps (16,4 LSB/dps),
 *   ODR 1125 Hz (divisor 0) com DLPF habilitado (~246 Hz / ~197 Hz).
 */
#ifndef ICM20948_H
#define ICM20948_H

#include "main.h"
#include <stdint.h>

#define ICM_BURST_LEN      13u     /* 1 byte de endereco + 12 de dados */
#define ICM_ACC_LSB_PER_G  2048    /* +-16 g */
#define ICM_GYR_LSB_PER_DPS_X10 164 /* 16,4 LSB/dps (x10, evita ponto flutuante) */

typedef enum {
    ICM_OK = 0,
    ICM_ERR_SPI,
    ICM_ERR_WHOAMI,
    ICM_ERR_CONFIG      /* leitura de volta dos registradores nao confere */
} icm_status_t;

/* Inicializacao bloqueante, so no boot (usa HAL_Delay). */
icm_status_t icm_init(SPI_HandleTypeDef *hspi);

/* Prepara o buffer de transmissao da rajada de leitura (ACCEL_XOUT_H..GYRO_ZOUT_L). */
void icm_prepare_burst_tx(uint8_t *tx);

/* Converte o buffer recebido (13 bytes) em acel[3] e giro[3]. */
void icm_parse_burst(const uint8_t *rx, int16_t acc[3], int16_t gyr[3]);

/* Controle do pino CS (software). */
void icm_cs_low(void);
void icm_cs_high(void);

#endif /* ICM20948_H */
