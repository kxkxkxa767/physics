#include "exp1_eddy_current.h"
#include "exp1_uart_protocol.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static bool uart_active;
static uint32_t uart_packets_started;
static uint32_t uart_packet_type_count[256];
static uint8_t *uart_rx_target;
static uint32_t cache_invalidate_calls;
static uint32_t cache_clean_invalidate_calls;
static uintptr_t last_invalidate_address;
static int32_t last_invalidate_length;
static uintptr_t last_clean_address;
static int32_t last_clean_length;

void Exp1Host_RecordInvalidate(void *address, int32_t length)
{
    ++cache_invalidate_calls;
    last_invalidate_address = (uintptr_t)address;
    last_invalidate_length = length;
}

void Exp1Host_RecordCleanInvalidate(void *address, int32_t length)
{
    ++cache_clean_invalidate_calls;
    last_clean_address = (uintptr_t)address;
    last_clean_length = length;
}

HAL_StatusTypeDef HAL_ADCEx_Calibration_Start(ADC_HandleTypeDef *hadc,
                                               uint32_t mode,
                                               uint32_t single_diff)
{
    (void)hadc; (void)mode; (void)single_diff;
    return HAL_OK;
}

HAL_StatusTypeDef HAL_ADC_Start_DMA(ADC_HandleTypeDef *hadc,
                                    uint32_t *data,
                                    uint32_t length)
{
    (void)hadc;
    assert(data == (uint32_t *)(void *)exp1_adc_dma_buffer);
    assert(length == EXP1_DMA_LENGTH);
    return HAL_OK;
}

HAL_StatusTypeDef HAL_ADC_Stop_DMA(ADC_HandleTypeDef *hadc)
{
    (void)hadc;
    return HAL_OK;
}

HAL_StatusTypeDef HAL_TIM_Base_Start(TIM_HandleTypeDef *htim)
{
    (void)htim;
    return HAL_OK;
}

HAL_StatusTypeDef HAL_TIM_Base_Stop(TIM_HandleTypeDef *htim)
{
    (void)htim;
    return HAL_OK;
}

HAL_StatusTypeDef HAL_UART_Transmit_IT(UART_HandleTypeDef *huart,
                                      const uint8_t *data,
                                      uint16_t length)
{
    (void)huart;
    assert(!uart_active);
    assert(length >= EXP1_PROTOCOL_FIXED_LENGTH);
    assert(data[0] == EXP1_PROTOCOL_HEADER0 && data[1] == EXP1_PROTOCOL_HEADER1);
    uart_active = true;
    ++uart_packets_started;
    ++uart_packet_type_count[data[3]];
    return HAL_OK;
}

HAL_StatusTypeDef HAL_UART_Receive_IT(UART_HandleTypeDef *huart,
                                     uint8_t *data,
                                     uint16_t length)
{
    (void)huart;
    assert(length == 1U);
    uart_rx_target = data;
    return HAL_OK;
}

static void drain_uart(void)
{
    unsigned guard = 32U;
    do
    {
        Exp1_Process();
        if (uart_active)
        {
            uart_active = false;
            Exp1_OnUartTxComplete();
        }
    } while ((uart_active || guard-- > 0U) && guard > 0U);
}

static void submit_block(uint32_t block_number, const uint16_t frames[6][6])
{
    uint8_t half = (uint8_t)(block_number & 1U);
    memcpy(&exp1_adc_dma_buffer[(uint32_t)half * EXP1_HALF_LENGTH],
           frames,
           EXP1_HALF_LENGTH * sizeof(uint16_t));
    if (half == 0U) Exp1_OnAdcHalfComplete();
    else Exp1_OnAdcComplete();
    Exp1_Process();
    if (uart_active)
    {
        uart_active = false;
        Exp1_OnUartTxComplete();
    }
}

static void constant_block(uint16_t frames[6][6], uint16_t value)
{
    unsigned frame;
    unsigned channel;
    for (frame = 0U; frame < 6U; ++frame)
    {
        for (channel = 0U; channel < 6U; ++channel)
        {
            frames[frame][channel] = value;
        }
    }
}

static void send_host_command(UART_HandleTypeDef *uart,
                              uint8_t command,
                              uint32_t sequence)
{
    uint8_t encoded[EXP1_PROTOCOL_FIXED_LENGTH];
    size_t length = Exp1Protocol_EncodePacket(command,
                                               sequence,
                                               NULL,
                                               0U,
                                               encoded,
                                               sizeof(encoded));
    size_t index;

    assert(length == sizeof(encoded));
    assert(uart_rx_target != NULL);
    for (index = 0U; index < length; ++index)
    {
        *uart_rx_target = encoded[index];
        Exp1_OnUartRxComplete(uart);
    }
    Exp1_Process();
}

static void test_protocol(void)
{
    static const uint8_t check[] = "123456789";
    uint8_t encoded[64];
    uint8_t payload[3] = {7U, 8U, 9U};
    size_t length;
    Exp1_ProtocolParser parser;
    Exp1_ProtocolPacket packet;
    Exp1_ProtocolParseResult result = EXP1_PROTOCOL_NEED_MORE;
    unsigned ready_count = 0U;
    size_t i;

    assert(Exp1Protocol_Crc16Ccitt(check, 9U) == 0x29B1U);
    length = Exp1Protocol_EncodePacket(EXP1_COMMAND_ARM, 42U,
                                       payload, sizeof(payload),
                                       encoded, sizeof(encoded));
    assert(length == 15U);
    Exp1Protocol_ParserInit(&parser);
    (void)Exp1Protocol_ParserPushByte(&parser, 0x00U, &packet);
    for (i = 0U; i < length; ++i)
    {
        result = Exp1Protocol_ParserPushByte(&parser, encoded[i], &packet);
    }
    assert(result == EXP1_PROTOCOL_PACKET_READY);
    assert(packet.sequence == 42U);
    assert(packet.packet_type == EXP1_COMMAND_ARM);
    assert(packet.payload_length == 3U);
    assert(memcmp(packet.payload, payload, 3U) == 0);

    encoded[10] ^= 0x01U;
    result = EXP1_PROTOCOL_NEED_MORE;
    for (i = 0U; i < length; ++i)
    {
        result = Exp1Protocol_ParserPushByte(&parser, encoded[i], &packet);
    }
    assert(result == EXP1_PROTOCOL_CRC_ERROR);

    /* Two complete packets pasted together must both be returned without reset. */
    encoded[10] ^= 0x01U;
    Exp1Protocol_ParserInit(&parser);
    for (i = 0U; i < length; ++i)
    {
        result = Exp1Protocol_ParserPushByte(&parser, encoded[i], &packet);
        if (result == EXP1_PROTOCOL_PACKET_READY) ++ready_count;
    }
    for (i = 0U; i < length; ++i)
    {
        result = Exp1Protocol_ParserPushByte(&parser, encoded[i], &packet);
        if (result == EXP1_PROTOCOL_PACKET_READY) ++ready_count;
    }
    assert(ready_count == 2U);
}

static Exp1_Config independent_config(void)
{
    Exp1_Config config;
    unsigned i;
    Exp1_GetDefaultConfig(&config);
    config.sensor_mode = EXP1_SENSOR_MODE_INDEPENDENT_6;
    config.baseline_sample_count = 12U;
    config.enable_raw_stream = false;
    config.minimum_trigger_delta = 50U;
    config.hysteresis_delta = 20U;
    config.minimum_event_interval_samples = 10U;
    config.event_timeout_samples = 600U;
    for (i = 0U; i < 6U; ++i)
    {
        config.sensor_position_m[i] = 0.1f * (float)i;
    }
    return config;
}

static void test_independent_history_and_physics(void)
{
    ADC_HandleTypeDef adc = {0};
    TIM_HandleTypeDef tim = {0};
    UART_HandleTypeDef uart = {0};
    Exp1_Config config = independent_config();
    uint16_t frames[6][6];
    uint16_t sample;
    Exp1_Diagnostics diag;
    Exp1_Result result;
    uint32_t block;
    uint32_t relative_frame;
    unsigned frame;
    unsigned channel;
    static const uint32_t peak_frame[6] = {30U, 90U, 150U, 210U, 270U, 330U};

    cache_invalidate_calls = 0U;
    cache_clean_invalidate_calls = 0U;
    assert(Exp1_Init(&config, &adc, &tim, &uart));
    assert(Exp1_StartCalibration());
    assert(cache_clean_invalidate_calls == 1U);
    assert((last_clean_address & 31U) == 0U);
    assert(last_clean_length == 160);

    for (frame = 0U; frame < 6U; ++frame)
    {
        for (channel = 0U; channel < 6U; ++channel)
        {
            frames[frame][channel] = (uint16_t)(1000U + frame * 10U + channel);
        }
    }
    submit_block(0U, frames);
    assert(cache_invalidate_calls == 1U);
    assert((last_invalidate_address & 31U) == 0U);
    assert(last_invalidate_length == 96);
    constant_block(frames, 1000U);
    submit_block(1U, frames);
    assert(cache_invalidate_calls == 2U);
    assert((last_invalidate_address & 31U) == 0U);
    assert(last_invalidate_length == 96);
    assert(Exp1_GetState() == EXP1_STATE_ARMED);
    assert(Exp1_GetHistorySample(3U, 2U, &sample));
    assert(sample == 1023U);
    Exp1_GetDiagnostics(&diag);
    assert(diag.processed_frames == 12U);
    assert(diag.dma_block_overruns == 0U);

    assert(Exp1_Arm());
    assert(Exp1_Start());
    drain_uart();

    for (block = 2U; block < 64U && Exp1_GetState() == EXP1_STATE_RUNNING; ++block)
    {
        for (frame = 0U; frame < 6U; ++frame)
        {
            relative_frame = (block - 2U) * 6U + frame;
            for (channel = 0U; channel < 6U; ++channel)
            {
                uint32_t distance = (relative_frame > peak_frame[channel])
                                  ? (relative_frame - peak_frame[channel])
                                  : (peak_frame[channel] - relative_frame);
                uint16_t pulse = (distance == 0U) ? 200U : ((distance == 1U) ? 100U : 0U);
                frames[frame][channel] = (uint16_t)(1000U + pulse);
            }
        }
        submit_block(block, frames);
    }
    drain_uart();
    assert(Exp1_GetState() == EXP1_STATE_COMPLETE);
    assert(Exp1_GetLatestResult(&result));
    assert(result.station_count == 6U);
    assert(result.velocity_count == 5U);
    assert(result.acceleration_count == 4U);
    assert(fabsf(result.event_time_s[0] - (30.0f / 6000.0f)) < 2.0e-6f);
    assert(fabsf(result.event_time_s[1] - ((90.0f / 6000.0f) + 7.3e-6f)) < 2.0e-6f);
    for (channel = 0U; channel < result.velocity_count; ++channel)
    {
        assert(result.velocity_mps[channel] > 9.9f && result.velocity_mps[channel] < 10.1f);
    }
    for (channel = 0U; channel < result.acceleration_count; ++channel)
    {
        assert(fabsf(result.acceleration_mps2[channel]) < 0.2f);
        assert(result.electromagnetic_force_N[channel] > 0.48f);
        assert(result.electromagnetic_power_W[channel] > 4.8f);
        assert(isfinite(result.dissipated_energy_power_J[channel]));
        assert(result.dissipated_energy_balance_J[channel] > 0.0f);
    }
    assert(result.mechanical_energy_J[4] < result.mechanical_energy_J[0]);
}

static void test_paired_mode(void)
{
    ADC_HandleTypeDef adc = {0};
    TIM_HandleTypeDef tim = {0};
    UART_HandleTypeDef uart = {0};
    Exp1_Config config;
    Exp1_Result result;
    uint16_t frames[6][6];
    static const uint32_t peaks[3] = {20U, 80U, 140U};
    uint32_t block;
    uint32_t motion_packets_before_request;
    unsigned frame;
    unsigned channel;

    Exp1_GetDefaultConfig(&config);
    config.baseline_sample_count = 6U;
    config.enable_raw_stream = false;
    config.minimum_trigger_delta = 50U;
    config.hysteresis_delta = 20U;
    config.sensor_position_m[0] = 0.0f; config.sensor_position_m[1] = 0.0f;
    config.sensor_position_m[2] = 0.1f; config.sensor_position_m[3] = 0.1f;
    config.sensor_position_m[4] = 0.2f; config.sensor_position_m[5] = 0.2f;

    assert(Exp1_Init(&config, &adc, &tim, &uart));
    assert(Exp1_StartCalibration());
    constant_block(frames, 2000U);
    submit_block(0U, frames);
    assert(Exp1_GetState() == EXP1_STATE_ARMED);
    assert(Exp1_Start());
    drain_uart();

    for (block = 1U; block < 30U && Exp1_GetState() == EXP1_STATE_RUNNING; ++block)
    {
        for (frame = 0U; frame < 6U; ++frame)
        {
            uint32_t relative = (block - 1U) * 6U + frame;
            for (channel = 0U; channel < 6U; ++channel)
            {
                uint32_t station = channel / 2U;
                uint32_t distance = (relative > peaks[station])
                                  ? (relative - peaks[station])
                                  : (peaks[station] - relative);
                uint16_t pulse = (distance == 0U) ? 180U : ((distance == 1U) ? 90U : 0U);
                frames[frame][channel] = (uint16_t)(2000U + pulse);
            }
        }
        submit_block(block, frames);
    }
    assert(Exp1_GetLatestResult(&result));
    assert(result.station_count == 3U);
    assert(result.velocity_count == 2U);
    assert(result.acceleration_count == 1U);

    drain_uart();
    motion_packets_before_request =
        uart_packet_type_count[EXP1_PACKET_MOTION_RESULT];
    send_host_command(&uart, EXP1_COMMAND_REQUEST_STATUS, 123U);
    drain_uart();
    assert(uart_packet_type_count[EXP1_PACKET_MOTION_RESULT]
           == motion_packets_before_request + 1U);
}

static void test_uniform_acceleration(void)
{
    ADC_HandleTypeDef adc = {0};
    TIM_HandleTypeDef tim = {0};
    UART_HandleTypeDef uart = {0};
    Exp1_Config config = independent_config();
    Exp1_Result result;
    uint16_t frames[6][6];
    static const uint32_t peaks[6] = {30U, 90U, 150U, 210U, 270U, 330U};
    const float initial_velocity_mps = 1.0f;
    const float expected_acceleration_mps2 = 2.0f;
    uint32_t block;
    unsigned frame;
    unsigned channel;

    config.baseline_sample_count = 6U;
    for (channel = 0U; channel < 6U; ++channel)
    {
        float time_s = (float)peaks[channel] / config.sample_rate_hz
                     + config.rank_time_offset_us[channel] * 1.0e-6f;
        config.sensor_position_m[channel] = initial_velocity_mps * time_s
            + 0.5f * expected_acceleration_mps2 * time_s * time_s;
    }

    assert(Exp1_Init(&config, &adc, &tim, &uart));
    assert(Exp1_StartCalibration());
    constant_block(frames, 3000U);
    submit_block(0U, frames);
    assert(Exp1_Start());
    drain_uart();

    for (block = 1U; block < 64U && Exp1_GetState() == EXP1_STATE_RUNNING; ++block)
    {
        for (frame = 0U; frame < 6U; ++frame)
        {
            uint32_t relative = (block - 1U) * 6U + frame;
            for (channel = 0U; channel < 6U; ++channel)
            {
                uint32_t distance = (relative > peaks[channel])
                                  ? (relative - peaks[channel])
                                  : (peaks[channel] - relative);
                uint16_t pulse = (distance == 0U) ? 220U : ((distance == 1U) ? 110U : 0U);
                frames[frame][channel] = (uint16_t)(3000U + pulse);
            }
        }
        submit_block(block, frames);
    }
    assert(Exp1_GetLatestResult(&result));
    assert(result.acceleration_count == 4U);
    for (channel = 0U; channel < result.acceleration_count; ++channel)
    {
        assert(fabsf(result.acceleration_mps2[channel] - expected_acceleration_mps2) < 0.05f);
    }
}

int main(void)
{
    test_protocol();
    test_independent_history_and_physics();
    test_paired_mode();
    test_uniform_acceleration();
    printf("exp1 host tests passed (%lu UART packets started)\n",
           (unsigned long)uart_packets_started);
    return 0;
}
