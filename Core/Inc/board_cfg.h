/**
 * board_cfg.h - Configuracao da placa e do pipeline do SmartVest.
 *
 * Tudo que precisa ser ajustado para a sua bancada fica aqui.
 */
#ifndef BOARD_CFG_H
#define BOARD_CFG_H

#include "main.h"

/* ---- Atuador (LED, rele ou driver de solenoide) -------------------------- */
/* Escolha um pino livre. Use um resistor de pull-down externo (10 kohm) para
 * o pino ficar em nivel baixo mesmo antes de o firmware iniciar (reset). */
#define ACT_GPIO_PORT        GPIOB
#define ACT_GPIO_PIN         GPIO_PIN_0
#define ACT_GPIO_CLK_ENABLE() __HAL_RCC_GPIOB_CLK_ENABLE()
#define ACT_PULSE_MS         200u   /* duracao do pulso de acionamento */

/* ---- Armamento (requisito R5) -------------------------------------------- */
/* Datasheet ICM-20948: ate 100 ms para aceitar leitura/escrita apos energizar
 * mais 35 ms de partida do giroscopio = 135 ms no pior caso. */
#define ARM_MIN_UPTIME_MS    135u
#define ARM_MIN_VALID_SAMPLES 100u  /* amostras validas antes de armar */

/* ---- Deteccao de falha do sensor ----------------------------------------- */
#define SAMPLE_TIMEOUT_MS    10u    /* sem amostra por mais que isso = falha */
#define STUCK_SAMPLES        50u    /* 6 eixos identicos por N amostras = travado */

/* ---- Watchdog ------------------------------------------------------------ */
#define ENABLE_IWDG          1
#define IWDG_TIMEOUT_MS      200u

/* ---- Limiares de teste da deteccao (PROVISORIOS) -------------------------
 * Estes valores NAO tem base experimental. Servem so para a bancada (por
 * exemplo, uma sacudida forte). Substituir apos a coleta de dados (M3/M4).
 * Sensor configurado em +-16 g (2048 LSB/g) e +-2000 dps (16,4 LSB/dps). */
#define DET_ACC_TH_G         8u     /* modulo da aceleracao, em g */
#define DET_ACC_N_SAMPLES    3u     /* amostras seguidas acima do limiar */
#define DET_GYR_TH_DPS       1000u  /* modulo da velocidade angular, em dps */
#define DET_GYR_N_SAMPLES    3u

#endif /* BOARD_CFG_H */
