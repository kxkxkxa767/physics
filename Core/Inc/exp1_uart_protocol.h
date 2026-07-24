/**
 * @file exp1_uart_protocol.h
 * @brief Experiment 1 little-endian UART framing and streaming parser.
 */
#ifndef EXP1_UART_PROTOCOL_H
#define EXP1_UART_PROTOCOL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define EXP1_PROTOCOL_HEADER0             0xA5U
#define EXP1_PROTOCOL_HEADER1             0x5AU
#define EXP1_PROTOCOL_VERSION             0x01U
#define EXP1_PROTOCOL_FIXED_LENGTH        12U
#define EXP1_PROTOCOL_MAX_PAYLOAD         300U
#define EXP1_PROTOCOL_MAX_PACKET_LENGTH   (EXP1_PROTOCOL_FIXED_LENGTH + EXP1_PROTOCOL_MAX_PAYLOAD)

typedef enum
{
    EXP1_PACKET_STATUS = 0x01,
    EXP1_PACKET_RAW_BLOCK = 0x02,
    EXP1_PACKET_SENSOR_EVENT = 0x03,
    EXP1_PACKET_MOTION_RESULT = 0x04,
    EXP1_PACKET_CALIBRATION_RESULT = 0x05,
    EXP1_PACKET_ERROR = 0x06,
    EXP1_PACKET_COMMAND_ACK = 0x10,
    EXP1_COMMAND_CALIBRATE = 0x80,
    EXP1_COMMAND_ARM = 0x81,
    EXP1_COMMAND_START = 0x82,
    EXP1_COMMAND_STOP = 0x83,
    EXP1_COMMAND_CLEAR = 0x84,
    EXP1_COMMAND_SET_CONFIG = 0x85,
    EXP1_COMMAND_REQUEST_STATUS = 0x86
} Exp1_PacketType;

typedef struct
{
    uint8_t version;
    uint8_t packet_type;
    uint16_t payload_length;
    uint32_t sequence;
    uint8_t payload[EXP1_PROTOCOL_MAX_PAYLOAD];
} Exp1_ProtocolPacket;

typedef enum
{
    EXP1_PROTOCOL_NEED_MORE = 0,
    EXP1_PROTOCOL_PACKET_READY,
    EXP1_PROTOCOL_CRC_ERROR,
    EXP1_PROTOCOL_LENGTH_ERROR
} Exp1_ProtocolParseResult;

typedef struct
{
    uint8_t buffer[EXP1_PROTOCOL_MAX_PACKET_LENGTH];
    uint16_t length;
} Exp1_ProtocolParser;

/** Calculate CRC16-CCITT (polynomial 0x1021, initial value 0xFFFF). */
uint16_t Exp1Protocol_Crc16Ccitt(const uint8_t *data, size_t length);

/**
 * Encode one protocol packet.
 *
 * CRC covers Version through the final payload byte; the two header bytes and
 * the CRC field itself are excluded.
 *
 * @return Encoded byte count, or zero if an argument/capacity is invalid.
 */
size_t Exp1Protocol_EncodePacket(uint8_t packet_type,
                                 uint32_t sequence,
                                 const uint8_t *payload,
                                 uint16_t payload_length,
                                 uint8_t *output,
                                 size_t output_capacity);

/** Reset a streaming parser to its header-search state. */
void Exp1Protocol_ParserInit(Exp1_ProtocolParser *parser);

/**
 * Push one byte into a streaming parser. The parser automatically resynchronizes
 * after malformed length fields and CRC errors.
 */
Exp1_ProtocolParseResult Exp1Protocol_ParserPushByte(Exp1_ProtocolParser *parser,
                                                     uint8_t byte,
                                                     Exp1_ProtocolPacket *packet);

#ifdef __cplusplus
}
#endif

#endif /* EXP1_UART_PROTOCOL_H */
