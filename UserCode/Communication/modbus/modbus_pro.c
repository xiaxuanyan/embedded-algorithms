//
// Created by 15902 on 2026/11/29.
//

#include "modbus_pro.h"

#include <string.h>

//功能码定义枚举
enum {
    FC_READ_COILS = 0x01, FC_READ_DISCRETE = 0x02,
    FC_READ_HOLDING = 0x03, FC_READ_INPUT = 0x04,
    FC_WRITE_COIL = 0x05, FC_WRITE_REGISTER = 0x06,
    FC_WRITE_COILS = 0x0F, FC_WRITE_REGISTERS = 0x10
};

//0x01：非法功能码
//0x02：非法数据地址（越界）
//0x03：非法数据值（数量/格式/值不对）
enum { EX_FUNCTION = 1, EX_ADDRESS = 2, EX_VALUE = 3 };

//CRC-16/MODBUS版，反射多项式0xA001，向右移一位验证，低位开始
static uint16_t crc16(const uint8_t *data,size_t len)
{
    uint16_t crc = 0xffff;
    for(uint16_t i = 0; i < len; i++)
    {
        crc ^= data[i];
        for(uint8_t j = 0; j < 8; j++)
        {
            if(crc & 0x0001){
                crc = (crc >> 1) ^ 0xA001;
            }else crc >>= 1;
        }
    }
    return crc;
}
// 拆分，拼接16bit函数
static uint16_t read_put16(const uint8_t *p)
{
    return (uint16_t)p[0] << 8 | p[1];
}

static void write_put16(uint8_t *p,uint16_t value)
{
    p[0] = (uint8_t)(value >> 8);
    p[1] = (uint8_t)value;
}

static mb_result_t finish_reply(uint8_t *tx, size_t len)
{
    uint16_t crc = crc16(tx,len);
    tx[len] = (uint8_t)crc;
    tx[len + 1] = (uint8_t)(crc>>8);
    return (mb_result_t){MB_REPLY, len  +2};
}

//判断条件出错时候返回的错误函数
static mb_result_t exception(const uint8_t *rx, uint8_t code, uint8_t *tx, size_t len)
{
    if (rx[0] == 0U)
    {
        return (mb_result_t){MB_IGNORED, 0};
    }
    if (len < 5U)
    {
        return (mb_result_t){MB_TX_TOO_SMALL, 0};
    }

    tx[0] = rx[0];
    tx[1] = (uint8_t)(rx[1] | 0x80u);                                   //tx[1] and tx[2]不太懂
    tx[2] = code;
    return finish_reply(tx,3U);
}

static bool in_map(uint16_t first, uint16_t count)
{
    return first < MB_POINT_COUNT && count <= MB_POINT_COUNT - first;
}

static size_t packed_bytes(uint16_t count)
{
    return ((size_t)count + 7u) / 8u;
}

static mb_result_t read_points(const mb_slave_t *slave, const uint8_t *rx,
                               size_t length, uint8_t *tx, size_t capacity)
{
    if (rx[0] == 0u) {
        return (mb_result_t){MB_IGNORED, 0};
    }
    if (length != 8u) {
        return exception(rx, EX_VALUE, tx, capacity);
    }

    uint16_t first = read_put16(&rx[2]);
    uint16_t count = read_put16(&rx[4]);

    bool bits = rx[1] == FC_READ_COILS || rx[1] == FC_READ_DISCRETE;
    if (count == 0U || count > (bits ? 2000u : 125u))
    {
        return exception(rx, EX_VALUE, tx, capacity);
    }

    if ( !in_map(first, count))
    {
        return exception(rx,EX_ADDRESS,tx,capacity);
    }

    size_t bytes = bits ? packed_bytes(count) : (size_t)count * 2;

    if (capacity < bytes + 5U)
    {
        return (mb_result_t){MB_TX_TOO_SMALL, 0};
    }

    tx[0] = rx[0];
    tx[1] = rx[1];
    tx[2] = bytes;
    if (bits)
    {
        const uint8_t *p = rx[1] ==  FC_READ_COILS ? slave->coils : slave->discrete_inputs;
        memset(tx + 3, 0, bytes);
        for (size_t i = 0; i < count; ++i)
        {
            if (p[first + i] != 0)
            {
                tx[3U + i / 8] |= (uint8_t)(1 << (i % 8));
            }
        }
    }else
    {
        const uint16_t *p = rx[1] == FC_READ_HOLDING ? slave->holding_registers : slave->input_registers;
        for (size_t i = 0; i < count; ++i)
        {
            write_put16(tx + 3U + i * 2U, p[first + i]);
        }

    }
    return finish_reply(tx,3U + bytes);
}

static mb_result_t write_points(mb_slave_t *slave, const uint8_t *rx,
                                size_t length, uint8_t *tx, size_t capacity)
{
    //不用看是否为广播，它只写
    uint8_t function = rx[1];
    bool bits = function == FC_WRITE_COILS || function == FC_WRITE_REGISTERS;
    if (bits && length < 9 || !bits && length != 8)
    {
        return exception(rx, EX_VALUE, tx, capacity);
    }
    uint16_t first = read_put16(&rx[2]);
    uint16_t field = read_put16(&rx[4]);    /* 单写为值，多写为数量 */
    uint16_t count = bits ? field : 1U;

    if (bits)
    {
        bool coils = function == FC_WRITE_COILS;
        if (count == 0U || count > (coils ? 1968u : 123U))
        {
            return exception(rx, EX_VALUE, tx, capacity);
        }

        size_t bytes = coils ? packed_bytes(count) : (size_t)count * 2;
        if (rx[6] != bytes || length != 9U + bytes)
        {
            return exception(rx, EX_VALUE, tx, capacity);
        }
    }else if (function == FC_WRITE_COIL && field != 0U && field != 0xFF00)
    {
        return exception(rx, EX_VALUE, tx, capacity);
    }
    if (!in_map(first, count))
    {
        return exception(rx, EX_ADDRESS, tx, capacity);
    }
    if (rx[0] != 0u && capacity < 8u) {
        return (mb_result_t){MB_TX_TOO_SMALL, 0};
    }

    /* 能导致本次请求失败的检查都已完成，此后才修改数据表。 */
    switch (function)
    {
    case FC_WRITE_COIL:
        //打开是发送0xFF00，所以要判断是开还是关
        slave->coils[first] = (uint8_t)(field != 0U);
        break;
    case FC_WRITE_REGISTER:
        slave->holding_registers[first] = field;
        break;
    case FC_WRITE_COILS:
        for (size_t i = 0; i < count; ++i)
        {
            slave->coils[first + i] = (uint8_t)(rx[7 + i / 8] >> (i % 8) & 1u);
        }
        break;
    case FC_WRITE_REGISTERS:
        for (size_t i = 0; i < count; ++i)
        {
            slave->holding_registers[first + i] = read_put16(&rx[7U + i * 2U]);
        }
        break;
    default:
        return exception(rx, EX_FUNCTION, tx, capacity);
    }

    if (rx[0] == 0u) {
        return (mb_result_t){MB_BROADCAST_APPLIED, 0};
    }
    memcpy(tx, rx, 6U);
    return finish_reply(tx,6U);
}

bool mb_slave_init(mb_slave_t *slave, uint8_t address)
{
    if (slave == NULL || address == 0u || address > 247u) {
        return false;
    }
    memset(slave, 0, sizeof *slave);
    slave->address = address;
    return true;
}

mb_result_t mb_slave_process(mb_slave_t *slave, const uint8_t *rx,
                             size_t rx_len, uint8_t *tx, size_t tx_capacity)
{
    if (slave == NULL || rx == NULL || (tx == NULL && tx_capacity != 0U)
        || slave->address == 0U || slave->address > 247u)
    {
        return (mb_result_t){MB_INVALID_ARGUMENT, 0};
    }
    //最短的合法帧也至少有 4 字节（1 字节站号 + 1 字节功能码 + 2 字节 CRC）
    if (rx_len < 4U || rx_len > MB_RTU_ADU_MAX
        || (rx[0] != 0u && rx[0] != slave->address))
    {
        return (mb_result_t){MB_IGNORED, 0};
    }

    size_t body_len = rx_len - 2U;
    uint16_t crc = crc16(rx, body_len);
    if (rx[body_len] != (uint8_t)crc || rx[body_len + 1U] != (uint8_t)(crc >> 8))
    {
        return (mb_result_t){MB_IGNORED, 0};
    }

    switch (rx[1]) {
    case FC_READ_COILS:
    case FC_READ_DISCRETE:
    case FC_READ_HOLDING:
    case FC_READ_INPUT:
        return read_points(slave, rx, rx_len, tx, tx_capacity);
    case FC_WRITE_COIL:
    case FC_WRITE_REGISTER:
    case FC_WRITE_COILS:
    case FC_WRITE_REGISTERS:
        return write_points(slave, rx, rx_len, tx, tx_capacity);
    default:
        return exception(rx, EX_FUNCTION, tx, tx_capacity);
    }
}


