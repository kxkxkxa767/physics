/**
 * @file exp1_uart_protocol.c
 * @brief Experiment 1 UART packet encoder and robust stream parser.
 */
#include "exp1_uart_protocol.h"

#include <string.h>

static uint16_t exp1_read_u16_le(const uint8_t *data)
{
    return (uint16_t)((uint16_t)data[0] | ((uint16_t)data[1] << 8));
}

static uint32_t exp1_read_u32_le(const uint8_t *data)
{
    return (uint32_t)data[0]
         | ((uint32_t)data[1] << 8)
         | ((uint32_t)data[2] << 16)
         | ((uint32_t)data[3] << 24);
}

static void exp1_write_u16_le(uint8_t *data, uint16_t value)
{
    data[0] = (uint8_t)(value & 0xFFU);
    data[1] = (uint8_t)((value >> 8) & 0xFFU);
}

static void exp1_write_u32_le(uint8_t *data, uint32_t value)
{
    data[0] = (uint8_t)(value & 0xFFU);
    data[1] = (uint8_t)((value >> 8) & 0xFFU);
    data[2] = (uint8_t)((value >> 16) & 0xFFU);
    data[3] = (uint8_t)((value >> 24) & 0xFFU);
}

uint16_t Exp1Protocol_Crc16Ccitt(const uint8_t *data, size_t length)
{
    uint16_t crc = 0xFFFFU;
    size_t i;
    uint8_t bit;

    if ((data == NULL) && (length != 0U))
    {
        return 0U;
    }

    for (i = 0U; i < length; ++i)
    {
        crc ^= (uint16_t)((uint16_t)data[i] << 8);
        for (bit = 0U; bit < 8U; ++bit)
        {
            crc = ((crc & 0x8000U) != 0U)
                ? (uint16_t)((crc << 1) ^ 0x1021U)
                : (uint16_t)(crc << 1);
        }
    }
    return crc;
}

size_t Exp1Protocol_EncodePacket(uint8_t packet_type,
                                 uint32_t sequence,
                                 const uint8_t *payload,
                                 uint16_t payload_length,
                                 uint8_t *output,
                                 size_t output_capacity)
{
    size_t packet_length = (size_t)payload_length + EXP1_PROTOCOL_FIXED_LENGTH;
    uint16_t crc;

    if ((output == NULL)
        || (payload_length > EXP1_PROTOCOL_MAX_PAYLOAD)
        || (output_capacity < packet_length)
        || ((payload == NULL) && (payload_length != 0U)))
    {
        return 0U;
    }

    output[0] = EXP1_PROTOCOL_HEADER0;
    output[1] = EXP1_PROTOCOL_HEADER1;
    output[2] = EXP1_PROTOCOL_VERSION;
    output[3] = packet_type;
    exp1_write_u16_le(&output[4], payload_length);
    exp1_write_u32_le(&output[6], sequence);
    if (payload_length != 0U)
    {
        (void)memcpy(&output[10], payload, payload_length);
    }
    crc = Exp1Protocol_Crc16Ccitt(&output[2], (size_t)payload_length + 8U);
    exp1_write_u16_le(&output[10U + payload_length], crc);
    return packet_length;
}

void Exp1Protocol_ParserInit(Exp1_ProtocolParser *parser)
{
    if (parser != NULL)
    {
        parser->length = 0U;
    }
}

static void exp1_parser_resync(Exp1_ProtocolParser *parser, uint8_t last_byte)
{
    if (last_byte == EXP1_PROTOCOL_HEADER0)
    {
        parser->buffer[0] = last_byte;
        parser->length = 1U;
    }
    else
    {
        parser->length = 0U;
    }
}

Exp1_ProtocolParseResult Exp1Protocol_ParserPushByte(Exp1_ProtocolParser *parser,
                                                     uint8_t byte,
                                                     Exp1_ProtocolPacket *packet)
{
    uint16_t payload_length;
    uint16_t expected_length;
    uint16_t expected_crc;
    uint16_t received_crc;

    if ((parser == NULL) || (packet == NULL))
    {
        return EXP1_PROTOCOL_LENGTH_ERROR;
    }

    if (parser->length == 0U)
    {
        if (byte == EXP1_PROTOCOL_HEADER0)
        {
            parser->buffer[0] = byte;
            parser->length = 1U;
        }
        return EXP1_PROTOCOL_NEED_MORE;
    }

    if (parser->length == 1U)
    {
        if (byte == EXP1_PROTOCOL_HEADER1)
        {
            parser->buffer[1] = byte;
            parser->length = 2U;
        }
        else
        {
            exp1_parser_resync(parser, byte);
        }
        return EXP1_PROTOCOL_NEED_MORE;
    }

    if (parser->length >= EXP1_PROTOCOL_MAX_PACKET_LENGTH)
    {
        exp1_parser_resync(parser, byte);
        return EXP1_PROTOCOL_LENGTH_ERROR;
    }

    parser->buffer[parser->length++] = byte;
    if (parser->length < 6U)
    {
        return EXP1_PROTOCOL_NEED_MORE;
    }

    payload_length = exp1_read_u16_le(&parser->buffer[4]);
    if (payload_length > EXP1_PROTOCOL_MAX_PAYLOAD)
    {
        exp1_parser_resync(parser, byte);
        return EXP1_PROTOCOL_LENGTH_ERROR;
    }

    expected_length = (uint16_t)(payload_length + EXP1_PROTOCOL_FIXED_LENGTH);
    if (parser->length < expected_length)
    {
        return EXP1_PROTOCOL_NEED_MORE;
    }
    if (parser->length != expected_length)
    {
        exp1_parser_resync(parser, byte);
        return EXP1_PROTOCOL_LENGTH_ERROR;
    }

    expected_crc = Exp1Protocol_Crc16Ccitt(&parser->buffer[2],
                                           (size_t)payload_length + 8U);
    received_crc = exp1_read_u16_le(&parser->buffer[10U + payload_length]);
    if (expected_crc != received_crc)
    {
        exp1_parser_resync(parser, byte);
        return EXP1_PROTOCOL_CRC_ERROR;
    }

    packet->version = parser->buffer[2];
    packet->packet_type = parser->buffer[3];
    packet->payload_length = payload_length;
    packet->sequence = exp1_read_u32_le(&parser->buffer[6]);
    if (payload_length != 0U)
    {
        (void)memcpy(packet->payload, &parser->buffer[10], payload_length);
    }
    parser->length = 0U;
    return EXP1_PROTOCOL_PACKET_READY;
}
