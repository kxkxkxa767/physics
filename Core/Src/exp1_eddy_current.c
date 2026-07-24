/**
 * @file exp1_eddy_current.c
 * @brief Runtime implementation for the copper-tube eddy-current experiment.
 */
#include "exp1_eddy_current.h"
#include "exp1_uart_protocol.h"

#include <math.h>
#include <string.h>

#define EXP1_TX_QUEUE_SLOTS       8U
#define EXP1_RX_RING_LENGTH       128U
#define EXP1_RX_RING_MASK         (EXP1_RX_RING_LENGTH - 1U)
#define EXP1_NO_CHANNEL           0xFFU
#define EXP1_CACHE_LINE_BYTES     32U

_Static_assert(EXP1_DMA_LENGTH == (2U * EXP1_HALF_LENGTH),
               "DMA length must contain exactly two half blocks");
_Static_assert(EXP1_HALF_LENGTH == (EXP1_CHANNEL_COUNT * EXP1_FRAMES_PER_BLOCK),
               "Each DMA half must contain six complete frames");
_Static_assert((EXP1_HISTORY_LENGTH & (EXP1_HISTORY_LENGTH - 1U)) == 0U,
               "History ring length must be a power of two");

typedef enum
{
    EXP1_DETECTOR_IDLE = 0,
    EXP1_DETECTOR_WAIT_RISING,
    EXP1_DETECTOR_TRACKING_PEAK,
    EXP1_DETECTOR_WAIT_FALLING,
    EXP1_DETECTOR_DONE
} Exp1_DetectorState;

typedef struct
{
    Exp1_DetectorState state;
    float previous_abs;
    float peak_abs;
    float peak_prev_abs;
    float peak_next_abs;
    float peak_signed;
    float peak_rank_offset_us;
    uint32_t peak_sample_index;
    float event_time_s;
    float interpolation_fraction;
    bool valid;
    Exp1_EventReason reason;
} Exp1_StationDetector;

typedef struct
{
    uint8_t bytes[EXP1_PROTOCOL_MAX_PACKET_LENGTH];
    uint16_t length;
} Exp1_TxSlot;

typedef struct
{
    uint8_t data[EXP1_PROTOCOL_MAX_PAYLOAD];
    uint16_t length;
    bool ok;
} Exp1_PayloadWriter;

#ifdef EXP1_HOST_TEST
uint16_t exp1_adc_dma_buffer[EXP1_DMA_LENGTH] __attribute__((aligned(32)));
#else
uint16_t exp1_adc_dma_buffer[EXP1_DMA_LENGTH]
    __attribute__((section(".dma_buffer"), aligned(32), used));
#endif

static ADC_HandleTypeDef *exp1_hadc;
static TIM_HandleTypeDef *exp1_htim;
static UART_HandleTypeDef *exp1_huart;
static Exp1_Config exp1_config;
static volatile Exp1_State exp1_state = EXP1_STATE_UNINITIALIZED;

static uint16_t hall1_history[EXP1_HISTORY_LENGTH];
static uint16_t hall2_history[EXP1_HISTORY_LENGTH];
static uint16_t hall3_history[EXP1_HISTORY_LENGTH];
static uint16_t hall4_history[EXP1_HISTORY_LENGTH];
static uint16_t hall5_history[EXP1_HISTORY_LENGTH];
static uint16_t hall6_history[EXP1_HISTORY_LENGTH];
static uint32_t history_write_index;
static uint32_t history_sample_count;

static volatile uint32_t dma_pending_sequence_plus_one[2];
static volatile uint32_t dma_callback_sequence;
static uint32_t processed_frames;
static uint32_t raw_block_count;

static float baseline_mean[EXP1_CHANNEL_COUNT];
static float baseline_m2[EXP1_CHANNEL_COUNT];
static float noise_stddev[EXP1_CHANNEL_COUNT];
static float max_noise_deviation[EXP1_CHANNEL_COUNT];
static float channel_high_threshold[EXP1_CHANNEL_COUNT];
static uint16_t calibration_min[EXP1_CHANNEL_COUNT];
static uint16_t calibration_max[EXP1_CHANNEL_COUNT];
static uint32_t baseline_frames;
static bool baseline_valid;

static uint8_t station_count;
static uint8_t station_channel_a[EXP1_MAX_STATIONS];
static uint8_t station_channel_b[EXP1_MAX_STATIONS];
static float station_position_m[EXP1_MAX_STATIONS];
static float station_threshold[EXP1_MAX_STATIONS];
static uint8_t station_order[EXP1_MAX_STATIONS];
static Exp1_StationDetector station_detector[EXP1_MAX_STATIONS];
static uint8_t next_expected_order;
static uint32_t measurement_start_sample;

static Exp1_Result latest_result;
static bool result_ready;

static Exp1_TxSlot tx_queue[EXP1_TX_QUEUE_SLOTS];
static volatile uint8_t tx_head;
static volatile uint8_t tx_tail;
static volatile bool tx_busy;
static uint32_t tx_sequence;

static uint8_t uart_rx_byte;
static uint8_t rx_ring[EXP1_RX_RING_LENGTH];
static volatile uint16_t rx_head;
static volatile uint16_t rx_tail;
static Exp1_ProtocolParser rx_parser;

static Exp1_Diagnostics diagnostics;

static bool exp1_is_finite(float value)
{
    return isfinite(value) != 0;
}

static float exp1_absf(float value)
{
    return (value < 0.0f) ? -value : value;
}

static float exp1_maxf(float a, float b)
{
    return (a > b) ? a : b;
}

static uint16_t exp1_read_u16_le(const uint8_t *data)
{
    return (uint16_t)((uint16_t)data[0] | ((uint16_t)data[1] << 8));
}

static float exp1_read_f32_le(const uint8_t *data)
{
    float value;
    (void)memcpy(&value, data, sizeof(value));
    return value;
}

static void writer_init(Exp1_PayloadWriter *writer)
{
    writer->length = 0U;
    writer->ok = true;
}

static void writer_bytes(Exp1_PayloadWriter *writer, const void *data, uint16_t length)
{
    if ((!writer->ok)
        || (data == NULL)
        || ((uint32_t)writer->length + length > EXP1_PROTOCOL_MAX_PAYLOAD))
    {
        writer->ok = false;
        return;
    }
    (void)memcpy(&writer->data[writer->length], data, length);
    writer->length = (uint16_t)(writer->length + length);
}

static void writer_u8(Exp1_PayloadWriter *writer, uint8_t value)
{
    writer_bytes(writer, &value, 1U);
}

static void writer_u16(Exp1_PayloadWriter *writer, uint16_t value)
{
    uint8_t bytes[2];
    bytes[0] = (uint8_t)(value & 0xFFU);
    bytes[1] = (uint8_t)((value >> 8) & 0xFFU);
    writer_bytes(writer, bytes, 2U);
}

static void writer_u32(Exp1_PayloadWriter *writer, uint32_t value)
{
    uint8_t bytes[4];
    bytes[0] = (uint8_t)(value & 0xFFU);
    bytes[1] = (uint8_t)((value >> 8) & 0xFFU);
    bytes[2] = (uint8_t)((value >> 16) & 0xFFU);
    bytes[3] = (uint8_t)((value >> 24) & 0xFFU);
    writer_bytes(writer, bytes, 4U);
}

static void writer_f32(Exp1_PayloadWriter *writer, float value)
{
    writer_bytes(writer, &value, (uint16_t)sizeof(value));
}

static bool queue_packet(uint8_t packet_type, const uint8_t *payload, uint16_t payload_length)
{
    uint8_t head = tx_head;
    uint8_t next_head = (uint8_t)((head + 1U) % EXP1_TX_QUEUE_SLOTS);
    uint32_t sequence = tx_sequence++;
    size_t encoded;

    if (next_head == tx_tail)
    {
        diagnostics.tx_queue_overflows++;
        return false;
    }

    encoded = Exp1Protocol_EncodePacket(packet_type,
                                        sequence,
                                        payload,
                                        payload_length,
                                        tx_queue[head].bytes,
                                        sizeof(tx_queue[head].bytes));
    if (encoded == 0U)
    {
        diagnostics.tx_queue_overflows++;
        return false;
    }
    tx_queue[head].length = (uint16_t)encoded;
    tx_head = next_head;
    return true;
}

static void uart_kick(void)
{
    uint8_t tail;

    if ((exp1_huart == NULL) || tx_busy || (tx_tail == tx_head))
    {
        return;
    }

    tail = tx_tail;
    tx_busy = true;
    if (HAL_UART_Transmit_IT(exp1_huart,
                            tx_queue[tail].bytes,
                            tx_queue[tail].length) != HAL_OK)
    {
        tx_busy = false;
    }
}

static void send_status(void)
{
    Exp1_PayloadWriter writer;
    writer_init(&writer);
    writer_u8(&writer, (uint8_t)exp1_state);
    writer_u8(&writer, baseline_valid ? 1U : 0U);
    writer_u16(&writer, 0U);
    writer_u32(&writer, processed_frames);
    writer_u32(&writer, diagnostics.dma_block_overruns);
    writer_u32(&writer, diagnostics.tx_queue_overflows);
    writer_u32(&writer, diagnostics.rx_crc_errors);
    writer_u32(&writer, diagnostics.rx_length_errors);
    if (writer.ok)
    {
        (void)queue_packet(EXP1_PACKET_STATUS, writer.data, writer.length);
    }
}

static void send_error(uint16_t code, uint16_t detail, uint32_t sample_index)
{
    Exp1_PayloadWriter writer;
    writer_init(&writer);
    writer_u16(&writer, code);
    writer_u16(&writer, detail);
    writer_u32(&writer, sample_index);
    if (writer.ok)
    {
        (void)queue_packet(EXP1_PACKET_ERROR, writer.data, writer.length);
    }
}

static void send_command_ack(uint8_t command, bool success, uint32_t request_sequence)
{
    Exp1_PayloadWriter writer;
    writer_init(&writer);
    writer_u8(&writer, command);
    writer_u8(&writer, success ? 0U : 1U);
    writer_u8(&writer, (uint8_t)exp1_state);
    writer_u8(&writer, 0U);
    writer_u32(&writer, request_sequence);
    if (writer.ok)
    {
        (void)queue_packet(EXP1_PACKET_COMMAND_ACK, writer.data, writer.length);
    }
}

static void send_calibration(void)
{
    Exp1_PayloadWriter writer;
    uint8_t channel;

    writer_init(&writer);
    writer_u32(&writer, baseline_frames);
    for (channel = 0U; channel < EXP1_CHANNEL_COUNT; ++channel)
    {
        writer_f32(&writer, baseline_mean[channel]);
    }
    for (channel = 0U; channel < EXP1_CHANNEL_COUNT; ++channel)
    {
        writer_f32(&writer, noise_stddev[channel]);
    }
    for (channel = 0U; channel < EXP1_CHANNEL_COUNT; ++channel)
    {
        writer_f32(&writer, max_noise_deviation[channel]);
    }
    for (channel = 0U; channel < EXP1_CHANNEL_COUNT; ++channel)
    {
        writer_f32(&writer, channel_high_threshold[channel]);
    }
    if (writer.ok)
    {
        (void)queue_packet(EXP1_PACKET_CALIBRATION_RESULT, writer.data, writer.length);
    }
}

static void send_raw_block(uint32_t first_sample_index, const uint16_t *block)
{
    Exp1_PayloadWriter writer;
    uint8_t i;

    writer_init(&writer);
    writer_u32(&writer, first_sample_index);
    for (i = 0U; i < EXP1_HALF_LENGTH; ++i)
    {
        writer_u16(&writer, block[i]);
    }
    if (writer.ok)
    {
        (void)queue_packet(EXP1_PACKET_RAW_BLOCK, writer.data, writer.length);
    }
}

static void send_sensor_event(uint8_t station, bool valid, Exp1_EventReason reason)
{
    Exp1_PayloadWriter writer;
    const Exp1_StationDetector *detector = &station_detector[station];
    uint32_t relative_peak = 0U;

    if (detector->peak_sample_index >= measurement_start_sample)
    {
        relative_peak = detector->peak_sample_index - measurement_start_sample;
    }

    writer_init(&writer);
    writer_u8(&writer, station);
    writer_u8(&writer, station_channel_a[station]);
    writer_u8(&writer, station_channel_b[station]);
    writer_u8(&writer, valid ? 1U : 0U);
    writer_u8(&writer, (uint8_t)reason);
    writer_u8(&writer, 0U);
    writer_u8(&writer, 0U);
    writer_u8(&writer, 0U);
    writer_u32(&writer, relative_peak);
    writer_f32(&writer, detector->interpolation_fraction);
    writer_f32(&writer, detector->event_time_s);
    writer_f32(&writer, station_position_m[station]);
    writer_f32(&writer, detector->peak_abs);
    writer_f32(&writer, station_threshold[station]);
    if (writer.ok)
    {
        (void)queue_packet(EXP1_PACKET_SENSOR_EVENT, writer.data, writer.length);
    }
}

static void send_motion_result(void)
{
    Exp1_PayloadWriter writer;
    uint8_t i;

    writer_init(&writer);
    writer_u8(&writer, latest_result.station_count);
    writer_u8(&writer, latest_result.velocity_count);
    writer_u8(&writer, latest_result.acceleration_count);
    writer_u8(&writer, latest_result.kinematics_estimate_assumptions_apply ? 1U : 0U);

    for (i = 0U; i < EXP1_MAX_STATIONS; ++i) writer_f32(&writer, latest_result.sensor_position_m[i]);
    for (i = 0U; i < EXP1_MAX_STATIONS; ++i) writer_f32(&writer, latest_result.event_time_s[i]);
    for (i = 0U; i < EXP1_MAX_STATIONS; ++i) writer_f32(&writer, latest_result.displacement_m[i]);
    for (i = 0U; i < EXP1_MAX_STATIONS; ++i) writer_u8(&writer, latest_result.event_valid[i] ? 1U : 0U);
    for (i = 0U; i < EXP1_MAX_STATIONS; ++i) writer_u8(&writer, (uint8_t)latest_result.event_reason[i]);
    for (i = 0U; i < EXP1_MAX_VELOCITIES; ++i) writer_f32(&writer, latest_result.velocity_time_s[i]);
    for (i = 0U; i < EXP1_MAX_VELOCITIES; ++i) writer_f32(&writer, latest_result.velocity_mps[i]);
    for (i = 0U; i < EXP1_MAX_ACCELERATIONS; ++i) writer_f32(&writer, latest_result.acceleration_time_s[i]);
    for (i = 0U; i < EXP1_MAX_ACCELERATIONS; ++i) writer_f32(&writer, latest_result.acceleration_mps2[i]);
    for (i = 0U; i < EXP1_MAX_ACCELERATIONS; ++i) writer_f32(&writer, latest_result.electromagnetic_force_N[i]);
    for (i = 0U; i < EXP1_MAX_ACCELERATIONS; ++i) writer_f32(&writer, latest_result.electromagnetic_power_W[i]);
    for (i = 0U; i < EXP1_MAX_ACCELERATIONS; ++i) writer_f32(&writer, latest_result.dissipated_energy_power_J[i]);
    for (i = 0U; i < EXP1_MAX_ACCELERATIONS; ++i) writer_f32(&writer, latest_result.dissipated_energy_balance_J[i]);
    for (i = 0U; i < EXP1_MAX_VELOCITIES; ++i) writer_f32(&writer, latest_result.mechanical_energy_time_s[i]);
    for (i = 0U; i < EXP1_MAX_VELOCITIES; ++i) writer_f32(&writer, latest_result.mechanical_energy_J[i]);

    if (writer.ok)
    {
        (void)queue_packet(EXP1_PACKET_MOTION_RESULT, writer.data, writer.length);
    }
}

static void history_clear(void)
{
    (void)memset(hall1_history, 0, sizeof(hall1_history));
    (void)memset(hall2_history, 0, sizeof(hall2_history));
    (void)memset(hall3_history, 0, sizeof(hall3_history));
    (void)memset(hall4_history, 0, sizeof(hall4_history));
    (void)memset(hall5_history, 0, sizeof(hall5_history));
    (void)memset(hall6_history, 0, sizeof(hall6_history));
    history_write_index = 0U;
    history_sample_count = 0U;
}

static void history_store(uint8_t sensor, uint16_t sample)
{
    switch (sensor)
    {
        case 0U: hall1_history[history_write_index] = sample; break;
        case 1U: hall2_history[history_write_index] = sample; break;
        case 2U: hall3_history[history_write_index] = sample; break;
        case 3U: hall4_history[history_write_index] = sample; break;
        case 4U: hall5_history[history_write_index] = sample; break;
        case 5U: hall6_history[history_write_index] = sample; break;
        default: break;
    }
}

static const uint16_t *history_for_sensor(uint8_t sensor)
{
    switch (sensor)
    {
        case 0U: return hall1_history;
        case 1U: return hall2_history;
        case 2U: return hall3_history;
        case 3U: return hall4_history;
        case 4U: return hall5_history;
        case 5U: return hall6_history;
        default: return NULL;
    }
}

static uint8_t rank_for_sensor(uint8_t sensor)
{
    uint8_t rank;
    for (rank = 0U; rank < EXP1_CHANNEL_COUNT; ++rank)
    {
        if (exp1_config.rank_to_sensor[rank] == sensor)
        {
            return rank;
        }
    }
    return EXP1_NO_CHANNEL;
}

static bool validate_config(const Exp1_Config *config)
{
    bool sensor_seen[EXP1_CHANNEL_COUNT] = {false, false, false, false, false, false};
    float positions[EXP1_MAX_STATIONS];
    uint8_t count;
    uint8_t i;
    uint8_t j;

    if ((config == NULL)
        || (!exp1_is_finite(config->sample_rate_hz))
        || (config->sample_rate_hz <= 0.0f)
        || (!exp1_is_finite(config->magnet_mass_kg))
        || (config->magnet_mass_kg <= 0.0f)
        || (!exp1_is_finite(config->gravity_mps2))
        || (config->gravity_mps2 <= 0.0f)
        || (config->baseline_sample_count < 2U)
        || (!exp1_is_finite(config->trigger_sigma))
        || (config->trigger_sigma <= 0.0f)
        || (config->raw_stream_decimation == 0U)
        || (!exp1_is_finite(config->minimum_valid_speed_mps))
        || (!exp1_is_finite(config->maximum_valid_speed_mps))
        || (config->minimum_valid_speed_mps <= 0.0f)
        || (config->maximum_valid_speed_mps <= config->minimum_valid_speed_mps))
    {
        return false;
    }

    if ((config->sensor_mode != EXP1_SENSOR_MODE_PAIRED_3)
        && (config->sensor_mode != EXP1_SENSOR_MODE_INDEPENDENT_6))
    {
        return false;
    }

    for (i = 0U; i < EXP1_CHANNEL_COUNT; ++i)
    {
        uint8_t sensor = config->rank_to_sensor[i];
        if ((sensor >= EXP1_CHANNEL_COUNT)
            || sensor_seen[sensor]
            || ((config->sensor_polarity[sensor] != 1)
                && (config->sensor_polarity[sensor] != -1))
            || (!exp1_is_finite(config->sensor_position_m[sensor]))
            || (!exp1_is_finite(config->rank_time_offset_us[i])))
        {
            return false;
        }
        sensor_seen[sensor] = true;
    }

    if (config->sensor_mode == EXP1_SENSOR_MODE_PAIRED_3)
    {
        count = 3U;
        for (i = 0U; i < count; ++i)
        {
            uint8_t a = config->pair_channel[i][0];
            uint8_t b = config->pair_channel[i][1];
            if ((a >= EXP1_CHANNEL_COUNT) || (b >= EXP1_CHANNEL_COUNT) || (a == b))
            {
                return false;
            }
            positions[i] = 0.5f * (config->sensor_position_m[a] + config->sensor_position_m[b]);
        }
    }
    else
    {
        count = EXP1_CHANNEL_COUNT;
        for (i = 0U; i < count; ++i)
        {
            positions[i] = config->sensor_position_m[i];
        }
    }

    for (i = 0U; i < count; ++i)
    {
        for (j = (uint8_t)(i + 1U); j < count; ++j)
        {
            if (exp1_absf(positions[i] - positions[j]) < 1.0e-6f)
            {
                return false;
            }
        }
    }
    return true;
}

static void setup_stations(void)
{
    uint8_t i;
    uint8_t j;

    if (exp1_config.sensor_mode == EXP1_SENSOR_MODE_PAIRED_3)
    {
        station_count = 3U;
        for (i = 0U; i < station_count; ++i)
        {
            uint8_t a = exp1_config.pair_channel[i][0];
            uint8_t b = exp1_config.pair_channel[i][1];
            station_channel_a[i] = a;
            station_channel_b[i] = b;
            station_position_m[i] = 0.5f * (exp1_config.sensor_position_m[a]
                                           + exp1_config.sensor_position_m[b]);
        }
    }
    else
    {
        station_count = EXP1_CHANNEL_COUNT;
        for (i = 0U; i < station_count; ++i)
        {
            station_channel_a[i] = i;
            station_channel_b[i] = EXP1_NO_CHANNEL;
            station_position_m[i] = exp1_config.sensor_position_m[i];
        }
    }

    for (i = 0U; i < station_count; ++i)
    {
        station_order[i] = i;
    }
    for (i = 1U; i < station_count; ++i)
    {
        uint8_t key = station_order[i];
        j = i;
        while ((j > 0U) && (station_position_m[station_order[j - 1U]] > station_position_m[key]))
        {
            station_order[j] = station_order[j - 1U];
            --j;
        }
        station_order[j] = key;
    }
}

static void reset_detectors(void)
{
    uint8_t i;
    for (i = 0U; i < station_count; ++i)
    {
        (void)memset(&station_detector[i], 0, sizeof(station_detector[i]));
        station_detector[i].state = EXP1_DETECTOR_WAIT_RISING;
        station_detector[i].reason = EXP1_EVENT_NOT_SEEN;
    }
    next_expected_order = 0U;
    result_ready = false;
    (void)memset(&latest_result, 0, sizeof(latest_result));
}

void Exp1_GetDefaultConfig(Exp1_Config *config)
{
    static const float offsets[EXP1_CHANNEL_COUNT] =
    {
        0.0f, 7.3f, 14.6f, 21.9f, 29.2f, 36.5f
    };
    static const float placeholder_positions[EXP1_CHANNEL_COUNT] =
    {
        0.0f, 0.0f, 0.20f, 0.20f, 0.40f, 0.40f
    };
    uint8_t i;

    if (config == NULL)
    {
        return;
    }
    (void)memset(config, 0, sizeof(*config));
    config->sensor_mode = EXP1_SENSOR_MODE_PAIRED_3;
    config->sample_rate_hz = 6000.0f;
    config->magnet_mass_kg = 0.050f;
    config->gravity_mps2 = 9.80665f;
    for (i = 0U; i < EXP1_CHANNEL_COUNT; ++i)
    {
        config->sensor_position_m[i] = placeholder_positions[i];
        config->sensor_polarity[i] = 1;
        config->rank_time_offset_us[i] = offsets[i];
        config->rank_to_sensor[i] = i;
    }
    config->pair_channel[0][0] = 0U; config->pair_channel[0][1] = 1U;
    config->pair_channel[1][0] = 2U; config->pair_channel[1][1] = 3U;
    config->pair_channel[2][0] = 4U; config->pair_channel[2][1] = 5U;
    config->baseline_sample_count = 3000U;
    config->trigger_sigma = 6.0f;
    config->minimum_trigger_delta = 128U;
    config->hysteresis_delta = 32U;
    config->minimum_event_interval_samples = 30U;
    /*
     * Allow enough time for a person to click START, position/release the
     * magnet, and let it pass all three stations.  The previous 5 s total
     * timeout routinely expired before the first real event in bench tests.
     */
    config->event_timeout_samples = 180000U;
    config->minimum_valid_speed_mps = 0.01f;
    config->maximum_valid_speed_mps = 100.0f;
    config->enable_raw_stream = true;
    config->raw_stream_decimation = 1U;
    config->dma_buffer_is_cacheable = true;
}

bool Exp1_Init(const Exp1_Config *config,
               ADC_HandleTypeDef *hadc,
               TIM_HandleTypeDef *htim,
               UART_HandleTypeDef *huart)
{
    if ((hadc == NULL)
        || (htim == NULL)
        || (huart == NULL)
        || (((uintptr_t)&exp1_adc_dma_buffer[0] & (EXP1_CACHE_LINE_BYTES - 1U)) != 0U)
        || (!validate_config(config)))
    {
        exp1_state = EXP1_STATE_ERROR;
        return false;
    }
#ifndef EXP1_HOST_TEST
    if ((uintptr_t)&exp1_adc_dma_buffer[0] != EXP1_DMA_BUFFER_ADDRESS)
    {
        exp1_state = EXP1_STATE_ERROR;
        return false;
    }
#endif

    exp1_hadc = hadc;
    exp1_htim = htim;
    exp1_huart = huart;
    exp1_config = *config;
    setup_stations();
    history_clear();
    (void)memset(&diagnostics, 0, sizeof(diagnostics));
    (void)memset(baseline_mean, 0, sizeof(baseline_mean));
    (void)memset(baseline_m2, 0, sizeof(baseline_m2));
    baseline_valid = false;
    result_ready = false;
    dma_pending_sequence_plus_one[0] = 0U;
    dma_pending_sequence_plus_one[1] = 0U;
    dma_callback_sequence = 0U;
    processed_frames = 0U;
    tx_head = 0U;
    tx_tail = 0U;
    tx_busy = false;
    tx_sequence = 0U;
    rx_head = 0U;
    rx_tail = 0U;
    Exp1Protocol_ParserInit(&rx_parser);
    exp1_state = EXP1_STATE_IDLE;
    (void)HAL_UART_Receive_IT(exp1_huart, &uart_rx_byte, 1U);
    send_status();
    return true;
}

static void invalidate_dma_half(uint8_t half)
{
    uintptr_t start;
    uintptr_t end;
    uintptr_t aligned_start;
    uintptr_t aligned_end;

    if (!exp1_config.dma_buffer_is_cacheable)
    {
        return;
    }
    start = (uintptr_t)&exp1_adc_dma_buffer[(uint32_t)half * EXP1_HALF_LENGTH];
    end = start + (EXP1_HALF_LENGTH * sizeof(uint16_t));
    aligned_start = start & ~((uintptr_t)EXP1_CACHE_LINE_BYTES - 1U);
    aligned_end = (end + EXP1_CACHE_LINE_BYTES - 1U)
                & ~((uintptr_t)EXP1_CACHE_LINE_BYTES - 1U);
    SCB_InvalidateDCache_by_Addr((void *)aligned_start,
                                (int32_t)(aligned_end - aligned_start));
}

static void prepare_dma_buffer_for_dma(void)
{
    uintptr_t start;
    uintptr_t end;
    uintptr_t aligned_start;
    uintptr_t aligned_end;

    if (!exp1_config.dma_buffer_is_cacheable)
    {
        return;
    }
    start = (uintptr_t)&exp1_adc_dma_buffer[0];
    end = start + sizeof(exp1_adc_dma_buffer);
    aligned_start = start & ~((uintptr_t)EXP1_CACHE_LINE_BYTES - 1U);
    aligned_end = (end + EXP1_CACHE_LINE_BYTES - 1U)
                & ~((uintptr_t)EXP1_CACHE_LINE_BYTES - 1U);
    SCB_CleanInvalidateDCache_by_Addr((void *)aligned_start,
                                     (int32_t)(aligned_end - aligned_start));
}

static void queue_dma_half_from_isr(uint8_t half)
{
    uint32_t sequence = dma_callback_sequence++;
    invalidate_dma_half(half);
    if (dma_pending_sequence_plus_one[half] != 0U)
    {
        diagnostics.dma_block_overruns++;
    }
    dma_pending_sequence_plus_one[half] = sequence + 1U;
}

void Exp1_OnAdcHalfComplete(void)
{
    queue_dma_half_from_isr(0U);
}

void Exp1_OnAdcComplete(void)
{
    queue_dma_half_from_isr(1U);
}

void Exp1_OnUartTxComplete(void)
{
    if (tx_busy)
    {
        tx_tail = (uint8_t)((tx_tail + 1U) % EXP1_TX_QUEUE_SLOTS);
        tx_busy = false;
    }
}

void Exp1_OnUartRxComplete(UART_HandleTypeDef *huart)
{
    uint16_t next_head;

    if ((huart == NULL) || (huart != exp1_huart))
    {
        return;
    }
    next_head = (uint16_t)((rx_head + 1U) & EXP1_RX_RING_MASK);
    if (next_head == rx_tail)
    {
        diagnostics.rx_length_errors++;
    }
    else
    {
        rx_ring[rx_head] = uart_rx_byte;
        rx_head = next_head;
    }
    (void)HAL_UART_Receive_IT(exp1_huart, &uart_rx_byte, 1U);
}

void Exp1_OnUartError(UART_HandleTypeDef *huart)
{
    if ((huart != NULL) && (huart == exp1_huart))
    {
        (void)HAL_UART_Receive_IT(exp1_huart, &uart_rx_byte, 1U);
    }
}

bool Exp1_StartCalibration(void)
{
    uint8_t channel;

    if ((exp1_state == EXP1_STATE_UNINITIALIZED)
        || (exp1_hadc == NULL)
        || (exp1_htim == NULL))
    {
        return false;
    }

    (void)HAL_TIM_Base_Stop(exp1_htim);
    (void)HAL_ADC_Stop_DMA(exp1_hadc);
    if (HAL_ADCEx_Calibration_Start(exp1_hadc, ADC_CALIB_OFFSET, ADC_SINGLE_ENDED) != HAL_OK)
    {
        exp1_state = EXP1_STATE_ERROR;
        send_error(1U, 0U, processed_frames);
        return false;
    }

    history_clear();
    processed_frames = 0U;
    raw_block_count = 0U;
    baseline_frames = 0U;
    baseline_valid = false;
    result_ready = false;
    dma_pending_sequence_plus_one[0] = 0U;
    dma_pending_sequence_plus_one[1] = 0U;
    dma_callback_sequence = 0U;
    for (channel = 0U; channel < EXP1_CHANNEL_COUNT; ++channel)
    {
        baseline_mean[channel] = 0.0f;
        baseline_m2[channel] = 0.0f;
        noise_stddev[channel] = 0.0f;
        max_noise_deviation[channel] = 0.0f;
        channel_high_threshold[channel] = (float)exp1_config.minimum_trigger_delta;
        calibration_min[channel] = UINT16_MAX;
        calibration_max[channel] = 0U;
    }
    (void)memset(exp1_adc_dma_buffer, 0, EXP1_DMA_LENGTH * sizeof(uint16_t));
    prepare_dma_buffer_for_dma();

    if (HAL_ADC_Start_DMA(exp1_hadc,
                          (uint32_t *)(void *)exp1_adc_dma_buffer,
                          EXP1_DMA_LENGTH) != HAL_OK)
    {
        exp1_state = EXP1_STATE_ERROR;
        send_error(2U, 0U, 0U);
        return false;
    }
    if (HAL_TIM_Base_Start(exp1_htim) != HAL_OK)
    {
        (void)HAL_ADC_Stop_DMA(exp1_hadc);
        exp1_state = EXP1_STATE_ERROR;
        send_error(3U, 0U, 0U);
        return false;
    }
    exp1_state = EXP1_STATE_CALIBRATING;
    send_status();
    return true;
}

bool Exp1_Arm(void)
{
    if ((!baseline_valid)
        || ((exp1_state != EXP1_STATE_ARMED)
            && (exp1_state != EXP1_STATE_COMPLETE)))
    {
        return false;
    }
    reset_detectors();
    exp1_state = EXP1_STATE_ARMED;
    send_status();
    return true;
}

bool Exp1_Start(void)
{
    if ((!baseline_valid) || (exp1_state != EXP1_STATE_ARMED))
    {
        return false;
    }
    reset_detectors();
    measurement_start_sample = processed_frames;
    exp1_state = EXP1_STATE_RUNNING;
    send_status();
    return true;
}

static void finalize_result(void)
{
    uint8_t ordered;
    uint8_t valid_prefix = next_expected_order;
    uint8_t velocity_index;
    uint8_t acceleration_index;
    float cumulative_power_J = 0.0f;
    float cumulative_balance_J = 0.0f;
    float kinetic_J[EXP1_MAX_VELOCITIES] = {0.0f};

    (void)memset(&latest_result, 0, sizeof(latest_result));
    latest_result.station_count = station_count;
    latest_result.kinematics_estimate_assumptions_apply = true;

    for (ordered = 0U; ordered < station_count; ++ordered)
    {
        uint8_t station = station_order[ordered];
        latest_result.sensor_position_m[ordered] = station_position_m[station];
        latest_result.displacement_m[ordered] = station_position_m[station]
                                               - station_position_m[station_order[0]];
        latest_result.event_valid[ordered] = station_detector[station].valid;
        latest_result.event_reason[ordered] = station_detector[station].reason;
        latest_result.event_time_s[ordered] = station_detector[station].valid
                                            ? station_detector[station].event_time_s
                                            : NAN;
    }

    latest_result.velocity_count = (valid_prefix >= 2U) ? (uint8_t)(valid_prefix - 1U) : 0U;
    for (velocity_index = 0U; velocity_index < latest_result.velocity_count; ++velocity_index)
    {
        float t0 = latest_result.event_time_s[velocity_index];
        float t1 = latest_result.event_time_s[velocity_index + 1U];
        float z0 = latest_result.sensor_position_m[velocity_index];
        float z1 = latest_result.sensor_position_m[velocity_index + 1U];
        float dt_s = t1 - t0;
        float midpoint_m = 0.5f * (z0 + z1);
        float speed_mps = (dt_s > 0.0f) ? ((z1 - z0) / dt_s) : NAN;
        float displacement_m = midpoint_m - latest_result.sensor_position_m[0];

        latest_result.velocity_time_s[velocity_index] = 0.5f * (t0 + t1);
        latest_result.velocity_mps[velocity_index] = speed_mps;
        kinetic_J[velocity_index] = 0.5f * exp1_config.magnet_mass_kg * speed_mps * speed_mps;
        latest_result.mechanical_energy_time_s[velocity_index] = latest_result.velocity_time_s[velocity_index];
        latest_result.mechanical_energy_J[velocity_index] = kinetic_J[velocity_index]
            - exp1_config.magnet_mass_kg * exp1_config.gravity_mps2 * displacement_m;
    }

    latest_result.acceleration_count = (latest_result.velocity_count >= 2U)
                                     ? (uint8_t)(latest_result.velocity_count - 1U)
                                     : 0U;
    for (acceleration_index = 0U;
         acceleration_index < latest_result.acceleration_count;
         ++acceleration_index)
    {
        uint8_t next = (uint8_t)(acceleration_index + 1U);
        float dt_s = latest_result.velocity_time_s[next]
                   - latest_result.velocity_time_s[acceleration_index];
        float acceleration_mps2 = (latest_result.velocity_mps[next]
                                 - latest_result.velocity_mps[acceleration_index]) / dt_s;
        float velocity_at_accel_mps = 0.5f * (latest_result.velocity_mps[next]
                                            + latest_result.velocity_mps[acceleration_index]);
        float force_N = exp1_config.magnet_mass_kg
                      * (exp1_config.gravity_mps2 - acceleration_mps2);
        float power_W = force_N * velocity_at_accel_mps;
        float midpoint_previous_m = 0.5f * (latest_result.sensor_position_m[acceleration_index]
                                          + latest_result.sensor_position_m[acceleration_index + 1U]);
        float midpoint_next_m = 0.5f * (latest_result.sensor_position_m[acceleration_index + 1U]
                                      + latest_result.sensor_position_m[acceleration_index + 2U]);
        float segment_loss_J = exp1_config.magnet_mass_kg * exp1_config.gravity_mps2
                             * (midpoint_next_m - midpoint_previous_m)
                             - (kinetic_J[next] - kinetic_J[acceleration_index]);

        latest_result.acceleration_time_s[acceleration_index] = 0.5f
            * (latest_result.velocity_time_s[next]
             + latest_result.velocity_time_s[acceleration_index]);
        latest_result.acceleration_mps2[acceleration_index] = acceleration_mps2;
        latest_result.electromagnetic_force_N[acceleration_index] = force_N;
        latest_result.electromagnetic_power_W[acceleration_index] = power_W;

        if (acceleration_index > 0U)
        {
            float integration_dt_s = latest_result.acceleration_time_s[acceleration_index]
                                   - latest_result.acceleration_time_s[acceleration_index - 1U];
            cumulative_power_J += 0.5f
                * (latest_result.electromagnetic_power_W[acceleration_index - 1U] + power_W)
                * integration_dt_s;
        }
        cumulative_balance_J += segment_loss_J;
        latest_result.dissipated_energy_power_J[acceleration_index] = cumulative_power_J;
        latest_result.dissipated_energy_balance_J[acceleration_index] = cumulative_balance_J;
    }
    result_ready = true;
    send_motion_result();
}

void Exp1_Stop(void)
{
    if ((exp1_htim != NULL) && (exp1_hadc != NULL))
    {
        (void)HAL_TIM_Base_Stop(exp1_htim);
        (void)HAL_ADC_Stop_DMA(exp1_hadc);
    }
    if ((exp1_state == EXP1_STATE_RUNNING) && (!result_ready))
    {
        finalize_result();
    }
    exp1_state = result_ready ? EXP1_STATE_COMPLETE : EXP1_STATE_IDLE;
    send_status();
}

static void finish_baseline(void)
{
    uint8_t channel;
    uint8_t station;

    for (channel = 0U; channel < EXP1_CHANNEL_COUNT; ++channel)
    {
        float lower_deviation;
        float upper_deviation;
        noise_stddev[channel] = sqrtf(baseline_m2[channel]
                                    / (float)(baseline_frames - 1U));
        lower_deviation = baseline_mean[channel] - (float)calibration_min[channel];
        upper_deviation = (float)calibration_max[channel] - baseline_mean[channel];
        max_noise_deviation[channel] = exp1_maxf(lower_deviation, upper_deviation);
        channel_high_threshold[channel] = exp1_maxf(
            (float)exp1_config.minimum_trigger_delta,
            exp1_config.trigger_sigma * noise_stddev[channel]);
    }

    for (station = 0U; station < station_count; ++station)
    {
        uint8_t a = station_channel_a[station];
        uint8_t b = station_channel_b[station];
        station_threshold[station] = (b == EXP1_NO_CHANNEL)
                                   ? channel_high_threshold[a]
                                   : 0.5f * (channel_high_threshold[a]
                                           + channel_high_threshold[b]);
    }
    baseline_valid = true;
    reset_detectors();
    exp1_state = EXP1_STATE_ARMED;
    send_calibration();
    send_status();
}

static void baseline_update(const uint16_t samples[EXP1_CHANNEL_COUNT])
{
    uint8_t channel;
    uint32_t new_count = baseline_frames + 1U;

    for (channel = 0U; channel < EXP1_CHANNEL_COUNT; ++channel)
    {
        float value = (float)samples[channel];
        float delta = value - baseline_mean[channel];
        baseline_mean[channel] += delta / (float)new_count;
        baseline_m2[channel] += delta * (value - baseline_mean[channel]);
        if (samples[channel] < calibration_min[channel]) calibration_min[channel] = samples[channel];
        if (samples[channel] > calibration_max[channel]) calibration_max[channel] = samples[channel];
    }
    baseline_frames = new_count;
    if (baseline_frames >= exp1_config.baseline_sample_count)
    {
        finish_baseline();
    }
}

static float station_signal(uint8_t station,
                            const float corrected[EXP1_CHANNEL_COUNT],
                            float *rank_offset_us)
{
    uint8_t a = station_channel_a[station];
    uint8_t b = station_channel_b[station];
    uint8_t rank_a = rank_for_sensor(a);
    float value_a = corrected[a];

    if (b == EXP1_NO_CHANNEL)
    {
        *rank_offset_us = exp1_config.rank_time_offset_us[rank_a];
        return value_a;
    }
    else
    {
        uint8_t rank_b = rank_for_sensor(b);
        float value_b = corrected[b];
        float abs_a = exp1_absf(value_a);
        float abs_b = exp1_absf(value_b);
        if ((abs_a > (4.0f * abs_b)) && (abs_a >= channel_high_threshold[a]))
        {
            *rank_offset_us = exp1_config.rank_time_offset_us[rank_a];
            return value_a;
        }
        if ((abs_b > (4.0f * abs_a)) && (abs_b >= channel_high_threshold[b]))
        {
            *rank_offset_us = exp1_config.rank_time_offset_us[rank_b];
            return value_b;
        }
        *rank_offset_us = 0.5f * (exp1_config.rank_time_offset_us[rank_a]
                                + exp1_config.rank_time_offset_us[rank_b]);
        return 0.5f * (value_a + value_b);
    }
}

static void reject_station_event(uint8_t station, Exp1_EventReason reason)
{
    station_detector[station].valid = false;
    station_detector[station].reason = reason;
    station_detector[station].event_time_s = NAN;
    send_sensor_event(station, false, reason);
    station_detector[station].state = EXP1_DETECTOR_WAIT_RISING;
    station_detector[station].peak_abs = 0.0f;
}

static void confirm_station_event(uint8_t station)
{
    Exp1_StationDetector *detector = &station_detector[station];
    float denominator = detector->peak_prev_abs
                      - (2.0f * detector->peak_abs)
                      + detector->peak_next_abs;
    float fraction = 0.0f;
    float relative_sample;
    float event_time_s;
    uint8_t expected_station;

    if (exp1_absf(denominator) > 1.0e-6f)
    {
        fraction = 0.5f * (detector->peak_prev_abs - detector->peak_next_abs)
                 / denominator;
        if (fraction > 0.5f) fraction = 0.5f;
        if (fraction < -0.5f) fraction = -0.5f;
    }
    detector->interpolation_fraction = fraction;
    relative_sample = (float)(detector->peak_sample_index - measurement_start_sample) + fraction;
    event_time_s = relative_sample / exp1_config.sample_rate_hz
                 + detector->peak_rank_offset_us * 1.0e-6f;
    detector->event_time_s = event_time_s;

    if (next_expected_order >= station_count)
    {
        reject_station_event(station, EXP1_EVENT_DUPLICATE);
        return;
    }
    expected_station = station_order[next_expected_order];
    if (station != expected_station)
    {
        reject_station_event(station, EXP1_EVENT_OUT_OF_ORDER);
        return;
    }

    if (next_expected_order > 0U)
    {
        uint8_t previous_station = station_order[next_expected_order - 1U];
        const Exp1_StationDetector *previous = &station_detector[previous_station];
        uint32_t sample_interval = detector->peak_sample_index - previous->peak_sample_index;
        float dt_s = event_time_s - previous->event_time_s;
        float dz_m = station_position_m[station] - station_position_m[previous_station];
        float speed_mps;

        if (detector->peak_sample_index <= previous->peak_sample_index || dt_s <= 0.0f)
        {
            reject_station_event(station, EXP1_EVENT_TIME_REVERSED);
            return;
        }
        if (sample_interval < exp1_config.minimum_event_interval_samples)
        {
            reject_station_event(station, EXP1_EVENT_DUPLICATE);
            return;
        }
        speed_mps = dz_m / dt_s;
        if ((speed_mps < exp1_config.minimum_valid_speed_mps)
            || (speed_mps > exp1_config.maximum_valid_speed_mps))
        {
            reject_station_event(station, EXP1_EVENT_SPEED_OUT_OF_RANGE);
            return;
        }
    }

    detector->valid = true;
    detector->reason = EXP1_EVENT_VALID;
    detector->state = EXP1_DETECTOR_DONE;
    send_sensor_event(station, true, EXP1_EVENT_VALID);
    ++next_expected_order;
    if (next_expected_order >= station_count)
    {
        finalize_result();
        exp1_state = EXP1_STATE_COMPLETE;
        send_status();
    }
}

static void detector_update(uint8_t station,
                            float signal,
                            float rank_offset_us,
                            uint32_t sample_index)
{
    Exp1_StationDetector *detector = &station_detector[station];
    float absolute = exp1_absf(signal);
    float high = station_threshold[station];
    float low = (high > (float)exp1_config.hysteresis_delta)
              ? (high - (float)exp1_config.hysteresis_delta)
              : 0.0f;

    switch (detector->state)
    {
        case EXP1_DETECTOR_WAIT_RISING:
            if (absolute >= high)
            {
                detector->state = EXP1_DETECTOR_TRACKING_PEAK;
                detector->peak_abs = absolute;
                detector->peak_prev_abs = detector->previous_abs;
                detector->peak_next_abs = absolute;
                detector->peak_signed = signal;
                detector->peak_sample_index = sample_index;
                detector->peak_rank_offset_us = rank_offset_us;
            }
            break;

        case EXP1_DETECTOR_TRACKING_PEAK:
            if (sample_index == detector->peak_sample_index + 1U)
            {
                detector->peak_next_abs = absolute;
            }
            if (absolute > detector->peak_abs)
            {
                detector->peak_prev_abs = detector->previous_abs;
                detector->peak_abs = absolute;
                detector->peak_next_abs = absolute;
                detector->peak_signed = signal;
                detector->peak_sample_index = sample_index;
                detector->peak_rank_offset_us = rank_offset_us;
            }
            else if (absolute < high)
            {
                detector->state = EXP1_DETECTOR_WAIT_FALLING;
            }
            break;

        case EXP1_DETECTOR_WAIT_FALLING:
            if (sample_index == detector->peak_sample_index + 1U)
            {
                detector->peak_next_abs = absolute;
            }
            if (absolute > detector->peak_abs)
            {
                detector->state = EXP1_DETECTOR_TRACKING_PEAK;
                detector->peak_prev_abs = detector->previous_abs;
                detector->peak_abs = absolute;
                detector->peak_next_abs = absolute;
                detector->peak_signed = signal;
                detector->peak_sample_index = sample_index;
                detector->peak_rank_offset_us = rank_offset_us;
            }
            else if (absolute <= low)
            {
                confirm_station_event(station);
            }
            break;

        case EXP1_DETECTOR_IDLE:
        case EXP1_DETECTOR_DONE:
        default:
            break;
    }
    detector->previous_abs = absolute;
}

static void process_frame(const uint16_t *frame)
{
    uint16_t sensor_sample[EXP1_CHANNEL_COUNT] = {0U};
    float corrected[EXP1_CHANNEL_COUNT];
    uint8_t rank;
    uint8_t sensor;
    uint8_t station;
    uint32_t sample_index = processed_frames;

    for (rank = 0U; rank < EXP1_CHANNEL_COUNT; ++rank)
    {
        sensor = exp1_config.rank_to_sensor[rank];
        sensor_sample[sensor] = frame[rank];
    }
    for (sensor = 0U; sensor < EXP1_CHANNEL_COUNT; ++sensor)
    {
        history_store(sensor, sensor_sample[sensor]);
    }
    history_write_index = (history_write_index + 1U) & EXP1_HISTORY_MASK;
    ++history_sample_count;
    ++processed_frames;
    diagnostics.processed_frames = processed_frames;

    if (exp1_state == EXP1_STATE_CALIBRATING)
    {
        baseline_update(sensor_sample);
        return;
    }
    if (exp1_state != EXP1_STATE_RUNNING)
    {
        return;
    }

    for (sensor = 0U; sensor < EXP1_CHANNEL_COUNT; ++sensor)
    {
        corrected[sensor] = (float)exp1_config.sensor_polarity[sensor]
                          * ((float)sensor_sample[sensor] - baseline_mean[sensor]);
    }
    for (station = 0U; station < station_count; ++station)
    {
        float rank_offset_us;
        float signal = station_signal(station, corrected, &rank_offset_us);
        detector_update(station, signal, rank_offset_us, sample_index);
    }

    if ((exp1_state == EXP1_STATE_RUNNING)
        && ((processed_frames - measurement_start_sample) >= exp1_config.event_timeout_samples))
    {
        for (station = 0U; station < station_count; ++station)
        {
            if (!station_detector[station].valid)
            {
                station_detector[station].reason = EXP1_EVENT_TIMEOUT;
                station_detector[station].event_time_s = NAN;
                station_detector[station].state = EXP1_DETECTOR_DONE;
            }
        }
        finalize_result();
        exp1_state = EXP1_STATE_COMPLETE;
        send_error(4U, next_expected_order, processed_frames);
        send_status();
    }
}

static void process_dma_block(uint8_t half, uint32_t sequence)
{
    const uint16_t *block = &exp1_adc_dma_buffer[(uint32_t)half * EXP1_HALF_LENGTH];
    uint32_t first_sample_index = sequence * EXP1_FRAMES_PER_BLOCK;
    uint8_t frame;

    if (first_sample_index != processed_frames)
    {
        send_error(5U, half, first_sample_index);
    }

    if (exp1_config.enable_raw_stream
        && ((raw_block_count % exp1_config.raw_stream_decimation) == 0U))
    {
        send_raw_block(first_sample_index, block);
    }
    ++raw_block_count;

    for (frame = 0U; frame < EXP1_FRAMES_PER_BLOCK; ++frame)
    {
        process_frame(&block[(uint32_t)frame * EXP1_CHANNEL_COUNT]);
    }
}

static bool pop_next_dma_block(uint8_t *half, uint32_t *sequence)
{
    uint32_t first = dma_pending_sequence_plus_one[0];
    uint32_t second = dma_pending_sequence_plus_one[1];

    if ((first == 0U) && (second == 0U))
    {
        return false;
    }
    if ((first != 0U) && ((second == 0U) || ((int32_t)(first - second) < 0)))
    {
        *half = 0U;
        *sequence = first - 1U;
        dma_pending_sequence_plus_one[0] = 0U;
    }
    else
    {
        *half = 1U;
        *sequence = second - 1U;
        dma_pending_sequence_plus_one[1] = 0U;
    }
    return true;
}

static bool apply_set_config(const Exp1_ProtocolPacket *packet)
{
    Exp1_Config candidate = exp1_config;
    uint8_t i;

    if ((packet->payload_length != 50U)
        || (exp1_state == EXP1_STATE_RUNNING)
        || (exp1_state == EXP1_STATE_CALIBRATING))
    {
        return false;
    }
    candidate.sensor_mode = (Exp1_SensorMode)packet->payload[0];
    candidate.enable_raw_stream = packet->payload[1] != 0U;
    candidate.raw_stream_decimation = exp1_read_u16_le(&packet->payload[2]);
    candidate.magnet_mass_kg = exp1_read_f32_le(&packet->payload[4]);
    candidate.gravity_mps2 = exp1_read_f32_le(&packet->payload[8]);
    for (i = 0U; i < EXP1_CHANNEL_COUNT; ++i)
    {
        candidate.sensor_position_m[i] = exp1_read_f32_le(&packet->payload[12U + (4U * i)]);
        candidate.sensor_polarity[i] = (int8_t)packet->payload[36U + i];
    }
    candidate.trigger_sigma = exp1_read_f32_le(&packet->payload[42]);
    candidate.minimum_trigger_delta = exp1_read_u16_le(&packet->payload[46]);
    candidate.hysteresis_delta = exp1_read_u16_le(&packet->payload[48]);
    if (!validate_config(&candidate))
    {
        return false;
    }
    exp1_config = candidate;
    setup_stations();
    if (baseline_valid)
    {
        uint8_t station;
        for (station = 0U; station < station_count; ++station)
        {
            uint8_t a = station_channel_a[station];
            uint8_t b = station_channel_b[station];
            station_threshold[station] = (b == EXP1_NO_CHANNEL)
                                       ? channel_high_threshold[a]
                                       : 0.5f * (channel_high_threshold[a]
                                               + channel_high_threshold[b]);
        }
    }
    return true;
}

static void handle_command(const Exp1_ProtocolPacket *packet)
{
    bool success = false;

    switch (packet->packet_type)
    {
        case EXP1_COMMAND_CALIBRATE:
            success = (packet->payload_length == 0U) && Exp1_StartCalibration();
            break;
        case EXP1_COMMAND_ARM:
            success = (packet->payload_length == 0U) && Exp1_Arm();
            break;
        case EXP1_COMMAND_START:
            success = (packet->payload_length == 0U) && Exp1_Start();
            break;
        case EXP1_COMMAND_STOP:
            if (packet->payload_length == 0U)
            {
                Exp1_Stop();
                success = true;
            }
            break;
        case EXP1_COMMAND_CLEAR:
            if ((packet->payload_length == 0U)
                && (exp1_state != EXP1_STATE_RUNNING)
                && (exp1_state != EXP1_STATE_CALIBRATING))
            {
                history_clear();
                reset_detectors();
                exp1_state = baseline_valid ? EXP1_STATE_ARMED : EXP1_STATE_IDLE;
                success = true;
            }
            break;
        case EXP1_COMMAND_SET_CONFIG:
            success = apply_set_config(packet);
            break;
        case EXP1_COMMAND_REQUEST_STATUS:
            if (packet->payload_length == 0U)
            {
                send_status();
                /*
                 * A status packet alone cannot reconstruct the seven derived
                 * plots if the one-shot result packet was not retained by the
                 * host.  Re-send the immutable latest result in COMPLETE.
                 */
                if (result_ready)
                {
                    send_motion_result();
                }
                success = true;
            }
            break;
        default:
            return;
    }
    send_command_ack(packet->packet_type, success, packet->sequence);
}

static void process_rx(void)
{
    while (rx_tail != rx_head)
    {
        uint8_t byte = rx_ring[rx_tail];
        Exp1_ProtocolPacket packet;
        Exp1_ProtocolParseResult result;
        rx_tail = (uint16_t)((rx_tail + 1U) & EXP1_RX_RING_MASK);
        result = Exp1Protocol_ParserPushByte(&rx_parser, byte, &packet);
        if (result == EXP1_PROTOCOL_PACKET_READY)
        {
            if (packet.version == EXP1_PROTOCOL_VERSION)
            {
                handle_command(&packet);
            }
        }
        else if (result == EXP1_PROTOCOL_CRC_ERROR)
        {
            diagnostics.rx_crc_errors++;
        }
        else if (result == EXP1_PROTOCOL_LENGTH_ERROR)
        {
            diagnostics.rx_length_errors++;
        }
        else
        {
            /* A partial frame is expected. */
        }
    }
}

void Exp1_Process(void)
{
    uint8_t half;
    uint32_t sequence;

    process_rx();
    while (pop_next_dma_block(&half, &sequence))
    {
        process_dma_block(half, sequence);
    }
    uart_kick();
}

Exp1_State Exp1_GetState(void)
{
    return exp1_state;
}

bool Exp1_GetLatestResult(Exp1_Result *result)
{
    if ((result == NULL) || (!result_ready))
    {
        return false;
    }
    *result = latest_result;
    return true;
}

void Exp1_GetDiagnostics(Exp1_Diagnostics *output)
{
    if (output != NULL)
    {
        *output = diagnostics;
    }
}

bool Exp1_GetHistorySample(uint8_t sensor,
                           uint32_t absolute_sample_index,
                           uint16_t *sample)
{
    const uint16_t *history = history_for_sensor(sensor);
    uint32_t oldest;

    if ((history == NULL) || (sample == NULL) || (absolute_sample_index >= history_sample_count))
    {
        return false;
    }
    oldest = (history_sample_count > EXP1_HISTORY_LENGTH)
           ? (history_sample_count - EXP1_HISTORY_LENGTH)
           : 0U;
    if (absolute_sample_index < oldest)
    {
        return false;
    }
    *sample = history[absolute_sample_index & EXP1_HISTORY_MASK];
    return true;
}
