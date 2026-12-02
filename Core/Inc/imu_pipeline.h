/**
 * imu_pipeline.h - Pipeline em tempo real: data-ready -> SPI/DMA -> deteccao -> atuador.
 *
 * Arquitetura (bare metal, sem RTOS):
 *   EXTI (prioridade 0)  : captura o timestamp e dispara a leitura SPI por DMA.
 *   DMA  (prioridade 1)  : ao concluir, le a amostra, roda a deteccao e aciona o pino.
 *   SysTick (prioridade 3): base de tempo do HAL.
 *   main                 : watchdog, falhas, fim do pulso do atuador, registro.
 */
#ifndef IMU_PIPELINE_H
#define IMU_PIPELINE_H

#include "main.h"
#include <stdint.h>

typedef struct {
    uint32_t seq;           /* contador sequencial (detecta perda de amostras) */
    uint32_t t_us;          /* timestamp da borda de data-ready, em us */
    int16_t  acc[3];
    int16_t  gyr[3];
} imu_sample_t;

/* Bits de falha (travadas ate o reset). Com qualquer falha o sistema fica desarmado. */
#define FAULT_WHOAMI    (1u << 0)
#define FAULT_CONFIG    (1u << 1)
#define FAULT_SPI       (1u << 2)
#define FAULT_TIMEOUT   (1u << 3)   /* sem amostra dentro de SAMPLE_TIMEOUT_MS */
#define FAULT_STUCK     (1u << 4)   /* 6 eixos identicos por muitas amostras */

typedef struct {
    uint32_t irq_count;     /* bordas de data-ready recebidas */
    uint32_t samples;       /* amostras lidas com sucesso */
    uint32_t overruns;      /* data-ready chegou com o DMA ainda ocupado (amostra perdida) */
    uint32_t spi_errors;
    uint32_t sat_acc;       /* amostras com acelerometro saturado */
    uint32_t sat_gyr;
    uint32_t dt_min_us;     /* menor e maior intervalo entre bordas de data-ready */
    uint32_t dt_max_us;
    uint16_t isr_max_us;    /* maior tempo de execucao do tratamento do DMA */
    uint16_t trig_latency_us; /* data-ready -> pino de acionamento, no ultimo disparo */
    uint32_t faults;
    uint8_t  armed;
    uint8_t  fired;
} pipeline_stats_t;

extern volatile pipeline_stats_t g_stats;   /* observe no depurador (Live Watch) */

/* Primeira coisa no main: deixa o pino do atuador em nivel baixo. */
void pipeline_safe_gpio_init(void);

/* Inicializa timer, DMA, sensor, watchdog e habilita o fluxo de amostras.
 * Retorna a mascara de falhas (0 = tudo certo). Chamar depois de MX_SPI1_Init(). */
uint32_t pipeline_start(SPI_HandleTypeDef *hspi);

/* Chamar no laco principal: kick do watchdog, timeout de amostras, fim do pulso. */
void pipeline_housekeeping(void);

/* Retira a proxima amostra do buffer (para registro/fusao). Retorna 1 se havia. */
uint8_t pipeline_pop(imu_sample_t *out);

/* Chamadas pelos callbacks da HAL (stm32c0xx_it / main). */
void pipeline_drdy_isr(void);
void pipeline_dma_done_isr(void);
void pipeline_spi_error_isr(void);

#endif /* IMU_PIPELINE_H */
