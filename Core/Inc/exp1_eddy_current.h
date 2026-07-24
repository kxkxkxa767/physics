/**
 * @file exp1_eddy_current.h
 * @brief Six-channel Hall acquisition and eddy-current motion estimation.
 */
#ifndef EXP1_EDDY_CURRENT_H
#define EXP1_EDDY_CURRENT_H

#include "stm32h7xx_hal.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define EXP1_CHANNEL_COUNT       6U
#define EXP1_FRAMES_PER_BLOCK    6U
#define EXP1_HALF_LENGTH         36U
#define EXP1_DMA_LENGTH          72U
#define EXP1_HISTORY_LENGTH      8192U
#define EXP1_HISTORY_MASK        8191U
#define EXP1_MAX_STATIONS        6U
#define EXP1_MAX_VELOCITIES      5U
#define EXP1_MAX_ACCELERATIONS   4U

/* Linker/MPU contract: cacheable D1 AXI SRAM, 32-byte aligned. */
#define EXP1_DMA_BUFFER_ADDRESS  ((uintptr_t)0x24018000UL)

extern uint16_t exp1_adc_dma_buffer[EXP1_DMA_LENGTH];

typedef enum
{
    EXP1_SENSOR_MODE_PAIRED_3 = 0,
    EXP1_SENSOR_MODE_INDEPENDENT_6 = 1
} Exp1_SensorMode;

typedef enum
{
    EXP1_STATE_UNINITIALIZED = 0,
    EXP1_STATE_IDLE,
    EXP1_STATE_CALIBRATING,
    EXP1_STATE_ARMED,
    EXP1_STATE_RUNNING,
    EXP1_STATE_COMPLETE,
    EXP1_STATE_ERROR
} Exp1_State;

typedef enum
{
    EXP1_EVENT_VALID = 0,
    EXP1_EVENT_NOT_SEEN,
    EXP1_EVENT_OUT_OF_ORDER,
    EXP1_EVENT_DUPLICATE,
    EXP1_EVENT_TIME_REVERSED,
    EXP1_EVENT_SPEED_OUT_OF_RANGE,
    EXP1_EVENT_TIMEOUT,
    EXP1_EVENT_INVALID_CONFIG
} Exp1_EventReason;

typedef struct
{
    Exp1_SensorMode sensor_mode;
    float sample_rate_hz;
    float magnet_mass_kg;
    float gravity_mps2;

    /* Indexed by physical sensor (Hall 1 ... Hall 6). Downward is positive. */
    float sensor_position_m[EXP1_CHANNEL_COUNT];
    int8_t sensor_polarity[EXP1_CHANNEL_COUNT];

    /* Indexed by ADC rank (Rank 1 ... Rank 6). */
    float rank_time_offset_us[EXP1_CHANNEL_COUNT];

    /* Map each ADC rank to a physical sensor index in the range 0 ... 5. */
    uint8_t rank_to_sensor[EXP1_CHANNEL_COUNT];

    /* Physical sensor indexes used by each paired measurement station. */
    uint8_t pair_channel[3][2];

    uint32_t baseline_sample_count;
    float trigger_sigma;
    uint16_t minimum_trigger_delta;
    uint16_t hysteresis_delta;
    uint32_t minimum_event_interval_samples;
    uint32_t event_timeout_samples;
    float minimum_valid_speed_mps;
    float maximum_valid_speed_mps;

    bool enable_raw_stream;
    uint16_t raw_stream_decimation;

    /* Must remain true for the linker-mapped cacheable D1 DMA buffer. */
    bool dma_buffer_is_cacheable;
} Exp1_Config;

typedef struct
{
    uint8_t station_count;
    uint8_t velocity_count;
    uint8_t acceleration_count;
    bool kinematics_estimate_assumptions_apply;

    float sensor_position_m[EXP1_MAX_STATIONS];
    float event_time_s[EXP1_MAX_STATIONS];
    float displacement_m[EXP1_MAX_STATIONS];
    bool event_valid[EXP1_MAX_STATIONS];
    Exp1_EventReason event_reason[EXP1_MAX_STATIONS];

    float velocity_time_s[EXP1_MAX_VELOCITIES];
    float velocity_mps[EXP1_MAX_VELOCITIES];

    float acceleration_time_s[EXP1_MAX_ACCELERATIONS];
    float acceleration_mps2[EXP1_MAX_ACCELERATIONS];
    float electromagnetic_force_N[EXP1_MAX_ACCELERATIONS];
    float electromagnetic_power_W[EXP1_MAX_ACCELERATIONS];
    float dissipated_energy_power_J[EXP1_MAX_ACCELERATIONS];
    float dissipated_energy_balance_J[EXP1_MAX_ACCELERATIONS];

    float mechanical_energy_time_s[EXP1_MAX_VELOCITIES];
    float mechanical_energy_J[EXP1_MAX_VELOCITIES];
} Exp1_Result;

typedef struct
{
    uint32_t processed_frames;
    uint32_t dma_block_overruns;
    uint32_t tx_queue_overflows;
    uint32_t rx_crc_errors;
    uint32_t rx_length_errors;
} Exp1_Diagnostics;

/** Populate non-hardware defaults. Magnet mass and sensor positions must be set. */
void Exp1_GetDefaultConfig(Exp1_Config *config);

/** Bind the actual CubeMX handles and validate the configuration. */
bool Exp1_Init(const Exp1_Config *config,
               ADC_HandleTypeDef *hadc,
               TIM_HandleTypeDef *htim,
               UART_HandleTypeDef *huart);

/** Calibrate the ADC, start circular DMA/TIM triggering, and collect the baseline. */
bool Exp1_StartCalibration(void);

/** Reset event detectors after baseline calibration. */
bool Exp1_Arm(void);

/** Begin event timing while the already-running acquisition continues. */
bool Exp1_Start(void);

/** Stop TIM/ADC acquisition and finalize any usable partial result. */
void Exp1_Stop(void);

/** Minimal ADC DMA half-complete ISR hook. */
void Exp1_OnAdcHalfComplete(void);

/** Minimal ADC DMA complete ISR hook. */
void Exp1_OnAdcComplete(void);

/** Minimal UART transmit-complete ISR hook. */
void Exp1_OnUartTxComplete(void);

/** Feed the byte completed by HAL_UART_Receive_IT and immediately re-arm reception. */
void Exp1_OnUartRxComplete(UART_HandleTypeDef *huart);

/** Re-arm one-byte command reception after a UART error callback. */
void Exp1_OnUartError(UART_HandleTypeDef *huart);

/** Perform all signal processing, physics calculations, command work, and UART starts. */
void Exp1_Process(void);

/** Return the current high-level experiment state. */
Exp1_State Exp1_GetState(void);

/** Copy the latest completed result if one is available. */
bool Exp1_GetLatestResult(Exp1_Result *result);

/** Copy counters useful for diagnosing timing and link capacity. */
void Exp1_GetDiagnostics(Exp1_Diagnostics *diagnostics);

/**
 * Read one raw physical-sensor sample from the six independent history rings.
 * absolute_sample_index is counted from the most recent calibration start.
 */
bool Exp1_GetHistorySample(uint8_t sensor,
                           uint32_t absolute_sample_index,
                           uint16_t *sample);

#ifdef __cplusplus
}
#endif

#endif /* EXP1_EDDY_CURRENT_H */
