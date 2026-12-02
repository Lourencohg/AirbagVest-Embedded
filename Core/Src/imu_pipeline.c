/**
 * imu_pipeline.c - Pipeline em tempo real do SmartVest (bare metal).
 *
 * Caminho critico (limitado e sem chamadas bloqueantes):
 *   borda de data-ready (EXTI) -> timestamp -> SPI+DMA -> parse -> deteccao -> GPIO
 *
 * Medicoes de tempo usam o TIM3 a 1 MHz (o Cortex-M0+ nao tem contador DWT).
 */
#include "imu_pipeline.h"
#include "board_cfg.h"
#include "icm20948.h"
#include "detector.h"
#include <string.h>

volatile pipeline_stats_t g_stats;

/* ---- Estado privado ------------------------------------------------------ */
#define RING_SIZE 16u                       /* potencia de 2 */

static SPI_HandleTypeDef *s_spi;
static DMA_HandleTypeDef  s_dma_rx;
static DMA_HandleTypeDef  s_dma_tx;
static uint8_t            s_tx[ICM_BURST_LEN];
static uint8_t            s_rx[ICM_BURST_LEN];
static volatile uint8_t   s_dma_busy;
static volatile uint8_t   s_running;

static imu_sample_t       s_ring[RING_SIZE];
static volatile uint8_t   s_head;           /* escrito so na ISR */
static volatile uint8_t   s_tail;           /* escrito so no main */

static detector_t         s_det;
static uint32_t           s_seq;
static uint32_t           s_cur_t_us;       /* timestamp da amostra em transferencia */
static uint16_t           s_cur_t16;        /* idem, 16 bits, para medir latencia */
static uint32_t           s_last_t_us;
static int16_t            s_prev_acc[3], s_prev_gyr[3];
static uint8_t            s_same_cnt;
static volatile uint32_t  s_last_sample_tick;
static volatile uint32_t  s_act_off_tick;
static volatile uint8_t   s_act_on;

/* ---- Timer de 1 MHz ------------------------------------------------------ */
static void tim_init(void)
{
    RCC->APBENR1 |= RCC_APBENR1_TIM3EN;
    (void)RCC->APBENR1;                      /* garante o clock antes de usar */
    TIM3->PSC = (SystemCoreClock / 1000000u) - 1u;
    TIM3->ARR = 0xFFFFu;
    TIM3->EGR = TIM_EGR_UG;
    TIM3->CR1 = TIM_CR1_CEN;
}

static inline uint16_t tim_now16(void) { return (uint16_t)TIM3->CNT; }

/* Timestamp de 32 bits: SO pode ser chamado do contexto da EXTI (prioridade 0),
 * que e o unico que escreve este estado. */
static uint32_t ts_unwrap_us(uint16_t now)
{
    static uint16_t last;
    static uint32_t acc;
    acc += (uint16_t)(now - last);
    last = now;
    return acc;
}

/* ---- Atuador ------------------------------------------------------------- */
void pipeline_safe_gpio_init(void)
{
    GPIO_InitTypeDef gi = {0};
    ACT_GPIO_CLK_ENABLE();
    HAL_GPIO_WritePin(ACT_GPIO_PORT, ACT_GPIO_PIN, GPIO_PIN_RESET);
    gi.Pin = ACT_GPIO_PIN;
    gi.Mode = GPIO_MODE_OUTPUT_PP;
    gi.Pull = GPIO_NOPULL;
    gi.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(ACT_GPIO_PORT, &gi);
    HAL_GPIO_WritePin(ACT_GPIO_PORT, ACT_GPIO_PIN, GPIO_PIN_RESET);
}

static inline void act_set(void) { ACT_GPIO_PORT->BSRR = ACT_GPIO_PIN; }
static inline void act_clr(void) { ACT_GPIO_PORT->BRR  = ACT_GPIO_PIN; }

static void set_fault(uint32_t f)
{
    g_stats.faults |= f;
    g_stats.armed = 0u;
}

/* Condicoes de armamento (R5). */
static inline uint8_t can_arm(void)
{
    return (uint8_t)((g_stats.faults == 0u) &&
                     (HAL_GetTick() >= ARM_MIN_UPTIME_MS) &&
                     (g_stats.samples >= ARM_MIN_VALID_SAMPLES) &&
                     (g_stats.fired == 0u));
}

/* ---- DMA ----------------------------------------------------------------- */
static void dma_init(void)
{
    __HAL_RCC_DMA1_CLK_ENABLE();

    s_dma_rx.Instance = DMA1_Channel1;
    s_dma_rx.Init.Request = DMA_REQUEST_SPI1_RX;
    s_dma_rx.Init.Direction = DMA_PERIPH_TO_MEMORY;
    s_dma_rx.Init.PeriphInc = DMA_PINC_DISABLE;
    s_dma_rx.Init.MemInc = DMA_MINC_ENABLE;
    s_dma_rx.Init.PeriphDataAlignment = DMA_PDATAALIGN_BYTE;
    s_dma_rx.Init.MemDataAlignment = DMA_MDATAALIGN_BYTE;
    s_dma_rx.Init.Mode = DMA_NORMAL;
    s_dma_rx.Init.Priority = DMA_PRIORITY_HIGH;
    if (HAL_DMA_Init(&s_dma_rx) != HAL_OK) { Error_Handler(); }
    __HAL_LINKDMA(s_spi, hdmarx, s_dma_rx);

    s_dma_tx.Instance = DMA1_Channel2;
    s_dma_tx.Init.Request = DMA_REQUEST_SPI1_TX;
    s_dma_tx.Init.Direction = DMA_MEMORY_TO_PERIPH;
    s_dma_tx.Init.PeriphInc = DMA_PINC_DISABLE;
    s_dma_tx.Init.MemInc = DMA_MINC_ENABLE;
    s_dma_tx.Init.PeriphDataAlignment = DMA_PDATAALIGN_BYTE;
    s_dma_tx.Init.MemDataAlignment = DMA_MDATAALIGN_BYTE;
    s_dma_tx.Init.Mode = DMA_NORMAL;
    s_dma_tx.Init.Priority = DMA_PRIORITY_HIGH;
    if (HAL_DMA_Init(&s_dma_tx) != HAL_OK) { Error_Handler(); }
    __HAL_LINKDMA(s_spi, hdmatx, s_dma_tx);

    /* Prioridades (Cortex-M0+ tem 4 niveis): EXTI 0 > DMA 1 > SysTick 3 */
    HAL_NVIC_SetPriority(DMA1_Channel1_IRQn, 1, 0);
    HAL_NVIC_EnableIRQ(DMA1_Channel1_IRQn);
    HAL_NVIC_SetPriority(DMA1_Channel2_3_IRQn, 1, 0);
    HAL_NVIC_EnableIRQ(DMA1_Channel2_3_IRQn);
}

/* Estes handlers ficam aqui. Se voce habilitar o DMA no CubeMX, ele vai gerar
 * os mesmos handlers em stm32c0xx_it.c: apague estes dois e a dma_init(). */
void DMA1_Channel1_IRQHandler(void)   { HAL_DMA_IRQHandler(&s_dma_rx); }
void DMA1_Channel2_3_IRQHandler(void) { HAL_DMA_IRQHandler(&s_dma_tx); }

/* ---- Inicializacao ------------------------------------------------------- */
static void iwdg_start(void)
{
#if ENABLE_IWDG
    /* LSI ~32 kHz, prescaler /32 -> ~1 kHz. Recarga = timeout em ms. */
    IWDG->KR = 0xCCCCu;
    IWDG->KR = 0x5555u;
    IWDG->PR = 3u;
    IWDG->RLR = IWDG_TIMEOUT_MS;
    while (IWDG->SR != 0u) { }
    IWDG->KR = 0xAAAAu;
    /* Congela o watchdog com o depurador parado (evita reset em breakpoints). */
    DBG->APBFZ1 |= DBG_APB_FZ1_DBG_IWDG_STOP;
#endif
}

uint32_t pipeline_start(SPI_HandleTypeDef *hspi)
{
    icm_status_t st;

    s_spi = hspi;
    memset((void *)&g_stats, 0, sizeof(g_stats));
    g_stats.dt_min_us = 0xFFFFFFFFu;
    detector_init(&s_det);
    icm_prepare_burst_tx(s_tx);

    tim_init();
    dma_init();

    st = icm_init(hspi);
    if (st != ICM_OK) {
        if (st == ICM_ERR_WHOAMI)      { set_fault(FAULT_WHOAMI); }
        else if (st == ICM_ERR_CONFIG) { set_fault(FAULT_CONFIG); }
        else                           { set_fault(FAULT_SPI); }
    } else {
        s_last_sample_tick = HAL_GetTick();
        s_running = 1u;                      /* libera o tratamento do data-ready */
    }
    iwdg_start();                            /* depois do init bloqueante */
    return g_stats.faults;
}

/* ---- Caminho critico ----------------------------------------------------- */
/* Contexto: EXTI (prioridade 0). */
void pipeline_drdy_isr(void)
{
    uint16_t t16 = tim_now16();
    uint32_t t_us;

    if (!s_running) { return; }

    t_us = ts_unwrap_us(t16);
    g_stats.irq_count++;
    if (s_last_t_us != 0u) {
        uint32_t dt = t_us - s_last_t_us;
        if (dt < g_stats.dt_min_us) { g_stats.dt_min_us = dt; }
        if (dt > g_stats.dt_max_us) { g_stats.dt_max_us = dt; }
    }
    s_last_t_us = t_us;

    if (s_dma_busy) {                        /* amostra anterior ainda em curso */
        g_stats.overruns++;
        return;
    }
    s_dma_busy = 1u;
    s_cur_t_us = t_us;
    s_cur_t16 = t16;

    icm_cs_low();
    if (HAL_SPI_TransmitReceive_DMA(s_spi, s_tx, s_rx, ICM_BURST_LEN) != HAL_OK) {
        icm_cs_high();
        s_dma_busy = 0u;
        g_stats.spi_errors++;
        set_fault(FAULT_SPI);
    }
}

static inline uint8_t is_sat(const int16_t v[3])
{
    return (uint8_t)((v[0] == INT16_MAX) || (v[0] == INT16_MIN) ||
                     (v[1] == INT16_MAX) || (v[1] == INT16_MIN) ||
                     (v[2] == INT16_MAX) || (v[2] == INT16_MIN));
}

/* Contexto: DMA (prioridade 1), chamado pelo callback da HAL ao fim da rajada. */
void pipeline_dma_done_isr(void)
{
    uint16_t t0 = tim_now16();
    imu_sample_t *s;
    uint8_t nxt, sat_a, sat_g, trig;
    uint16_t dur;

    icm_cs_high();

    s = &s_ring[s_head];
    s->seq = ++s_seq;
    s->t_us = s_cur_t_us;
    icm_parse_burst(s_rx, s->acc, s->gyr);
    s_dma_busy = 0u;

    g_stats.samples++;
    s_last_sample_tick = HAL_GetTick();

    /* Sensor travado: os 6 eixos iguais por muitas amostras seguidas. */
    if ((memcmp(s->acc, s_prev_acc, sizeof(s_prev_acc)) == 0) &&
        (memcmp(s->gyr, s_prev_gyr, sizeof(s_prev_gyr)) == 0)) {
        if (++s_same_cnt >= STUCK_SAMPLES) { set_fault(FAULT_STUCK); }
    } else {
        s_same_cnt = 0u;
    }
    memcpy(s_prev_acc, s->acc, sizeof(s_prev_acc));
    memcpy(s_prev_gyr, s->gyr, sizeof(s_prev_gyr));

    sat_a = is_sat(s->acc);
    sat_g = is_sat(s->gyr);
    if (sat_a) { g_stats.sat_acc++; }
    if (sat_g) { g_stats.sat_gyr++; }

    trig = detector_step(&s_det, s->acc, s->gyr, (uint8_t)(sat_a | sat_g));

    g_stats.armed = can_arm();
    if (trig && g_stats.armed) {
        act_set();                           /* aciona o atuador */
        g_stats.trig_latency_us = (uint16_t)(tim_now16() - s_cur_t16);
        s_act_off_tick = HAL_GetTick() + ACT_PULSE_MS;
        s_act_on = 1u;
        g_stats.fired = 1u;
        g_stats.armed = 0u;
    }

    nxt = (uint8_t)((s_head + 1u) & (RING_SIZE - 1u));
    if (nxt != s_tail) { s_head = nxt; }     /* se cheio, descarta (so registro) */

    dur = (uint16_t)(tim_now16() - t0);
    if (dur > g_stats.isr_max_us) { g_stats.isr_max_us = dur; }
}

void pipeline_spi_error_isr(void)
{
    icm_cs_high();
    s_dma_busy = 0u;
    g_stats.spi_errors++;
    set_fault(FAULT_SPI);
}

/* ---- Laco principal ------------------------------------------------------ */
uint8_t pipeline_pop(imu_sample_t *out)
{
    if (s_tail == s_head) { return 0u; }
    *out = s_ring[s_tail];
    s_tail = (uint8_t)((s_tail + 1u) & (RING_SIZE - 1u));
    return 1u;
}

void pipeline_housekeeping(void)
{
    uint32_t now = HAL_GetTick();

#if ENABLE_IWDG
    IWDG->KR = 0xAAAAu;                      /* kick */
#endif

    /* Fim do pulso do atuador. */
    if (s_act_on && ((int32_t)(now - s_act_off_tick) >= 0)) {
        act_clr();
        s_act_on = 0u;
    }

    /* Sem amostras: sensor parado ou desconectado. */
    if (s_running && ((now - s_last_sample_tick) > SAMPLE_TIMEOUT_MS)) {
        set_fault(FAULT_TIMEOUT);
    }
}
