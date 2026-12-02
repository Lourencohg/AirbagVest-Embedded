/**
 * detector.h - Deteccao de evento por limiares, so com aritmetica inteira.
 *
 * Roda no contexto de interrupcao (caminho critico), entao tem tempo de
 * execucao limitado e constante. Como o STM32C051 (Cortex-M0+) nao tem FPU,
 * nao usa ponto flutuante: compara o modulo ao quadrado em contagens brutas.
 *
 * Os limiares em board_cfg.h sao PROVISORIOS (sem base experimental).
 */
#ifndef DETECTOR_H
#define DETECTOR_H

#include <stdint.h>

typedef struct {
    uint32_t acc_th2;       /* limiar da aceleracao ao quadrado (contagens^2) */
    uint32_t gyr_th2;       /* limiar do giro ao quadrado (contagens^2) */
    uint8_t  acc_n;
    uint8_t  gyr_n;
    uint8_t  acc_cnt;
    uint8_t  gyr_cnt;
} detector_t;

void detector_init(detector_t *d);

/* Retorna 1 quando o evento e detectado. 'sat' = 1 se algum eixo saturou. */
uint8_t detector_step(detector_t *d, const int16_t acc[3], const int16_t gyr[3], uint8_t sat);

#endif /* DETECTOR_H */
