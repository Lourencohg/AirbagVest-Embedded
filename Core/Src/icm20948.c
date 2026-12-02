/**
 * icm20948.c - Driver minimo do ICM-20948 por SPI.
 * Enderecos e bits conferidos com o datasheet DS-000189 Rev. 1.5.
 */
#include "icm20948.h"

/* Banco 0 */
#define REG_WHO_AM_I        0x00u   /* reset = 0xEA */
#define REG_USER_CTRL       0x03u   /* bit 4 = I2C_IF_DIS */
#define REG_PWR_MGMT_1      0x06u   /* bit 7 = DEVICE_RESET, bit 6 = SLEEP */
#define REG_PWR_MGMT_2      0x07u
#define REG_INT_PIN_CFG     0x0Fu   /* 0x00 = ativo alto, push-pull, pulso 50 us */
#define REG_INT_ENABLE_1    0x11u   /* bit 0 = RAW_DATA_0_RDY_EN */
#define REG_ACCEL_XOUT_H    0x2Du
#define REG_BANK_SEL        0x7Fu   /* bits 5:4 = USER_BANK */

/* Banco 2 */
#define REG2_GYRO_SMPLRT_DIV    0x00u
#define REG2_GYRO_CONFIG_1      0x01u  /* DLPFCFG[5:3] FS_SEL[2:1] FCHOICE[0] */
#define REG2_ACCEL_SMPLRT_DIV_1 0x10u
#define REG2_ACCEL_SMPLRT_DIV_2 0x11u
#define REG2_ACCEL_CONFIG       0x14u  /* DLPFCFG[5:3] FS_SEL[2:1] FCHOICE[0] */

#define WHO_AM_I_VALUE      0xEAu
#define SPI_TIMEOUT_MS      5u

/* FS_SEL = 3 (+-16 g / +-2000 dps), DLPFCFG = 0, FCHOICE = 1 (DLPF ligado). */
#define CFG_FS3_DLPF0       0x07u

static SPI_HandleTypeDef *s_spi;

void icm_cs_low(void)  { HAL_GPIO_WritePin(SPI_CS_GPIO_Port, SPI_CS_Pin, GPIO_PIN_RESET); }
void icm_cs_high(void) { HAL_GPIO_WritePin(SPI_CS_GPIO_Port, SPI_CS_Pin, GPIO_PIN_SET); }

static icm_status_t wr(uint8_t reg, uint8_t val)
{
    uint8_t d[2] = { (uint8_t)(reg & 0x7Fu), val };
    icm_cs_low();
    HAL_StatusTypeDef st = HAL_SPI_Transmit(s_spi, d, 2, SPI_TIMEOUT_MS);
    icm_cs_high();
    return (st == HAL_OK) ? ICM_OK : ICM_ERR_SPI;
}

static icm_status_t rd(uint8_t reg, uint8_t *val)
{
    uint8_t tx[2] = { (uint8_t)(reg | 0x80u), 0u };
    uint8_t rx[2] = { 0u, 0u };
    icm_cs_low();
    HAL_StatusTypeDef st = HAL_SPI_TransmitReceive(s_spi, tx, rx, 2, SPI_TIMEOUT_MS);
    icm_cs_high();
    *val = rx[1];
    return (st == HAL_OK) ? ICM_OK : ICM_ERR_SPI;
}

static icm_status_t bank(uint8_t b)
{
    return wr(REG_BANK_SEL, (uint8_t)(b << 4));
}

/* Escreve e confere por leitura de volta. */
static icm_status_t wr_check(uint8_t reg, uint8_t val)
{
    uint8_t back = 0;
    icm_status_t s = wr(reg, val);
    if (s != ICM_OK) { return s; }
    s = rd(reg, &back);
    if (s != ICM_OK) { return s; }
    return (back == val) ? ICM_OK : ICM_ERR_CONFIG;
}

#define TRY(x) do { icm_status_t _s = (x); if (_s != ICM_OK) { return _s; } } while (0)

icm_status_t icm_init(SPI_HandleTypeDef *hspi)
{
    uint8_t id = 0;
    s_spi = hspi;

    icm_cs_high();
    HAL_Delay(100);                         /* partida do chip: ate 100 ms */

    TRY(bank(0));
    TRY(rd(REG_WHO_AM_I, &id));
    if (id != WHO_AM_I_VALUE) { return ICM_ERR_WHOAMI; }

    TRY(wr(REG_PWR_MGMT_1, 0x80u));         /* DEVICE_RESET */
    HAL_Delay(100);
    TRY(bank(0));
    TRY(wr(REG_PWR_MGMT_1, 0x01u));         /* sai do sleep, clock automatico */
    HAL_Delay(50);                          /* giroscopio: 35 ms de partida */

    TRY(rd(REG_WHO_AM_I, &id));             /* confere de novo apos o reset */
    if (id != WHO_AM_I_VALUE) { return ICM_ERR_WHOAMI; }

    TRY(wr(REG_USER_CTRL, 0x10u));          /* I2C_IF_DIS: so SPI (recomendado) */
    TRY(wr_check(REG_PWR_MGMT_2, 0x00u));   /* acel e giro ligados */

    /* Faixas, filtro e taxa (banco 2) */
    TRY(bank(2));
    TRY(wr_check(REG2_GYRO_SMPLRT_DIV, 0x00u));        /* 1125 Hz */
    TRY(wr_check(REG2_GYRO_CONFIG_1, CFG_FS3_DLPF0));  /* +-2000 dps */
    TRY(wr_check(REG2_ACCEL_SMPLRT_DIV_1, 0x00u));
    TRY(wr_check(REG2_ACCEL_SMPLRT_DIV_2, 0x00u));     /* 1125 Hz */
    TRY(wr_check(REG2_ACCEL_CONFIG, CFG_FS3_DLPF0));   /* +-16 g */

    /* Interrupcao de dados prontos (banco 0) */
    TRY(bank(0));
    TRY(wr_check(REG_INT_PIN_CFG, 0x00u));
    TRY(wr_check(REG_INT_ENABLE_1, 0x01u));
    return ICM_OK;
}

void icm_prepare_burst_tx(uint8_t *tx)
{
    uint32_t i;
    tx[0] = (uint8_t)(REG_ACCEL_XOUT_H | 0x80u);
    for (i = 1; i < ICM_BURST_LEN; i++) { tx[i] = 0u; }
}

void icm_parse_burst(const uint8_t *rx, int16_t acc[3], int16_t gyr[3])
{
    uint32_t i;
    for (i = 0; i < 3u; i++) {
        acc[i] = (int16_t)(((uint16_t)rx[1u + 2u * i] << 8) | rx[2u + 2u * i]);
        gyr[i] = (int16_t)(((uint16_t)rx[7u + 2u * i] << 8) | rx[8u + 2u * i]);
    }
}
