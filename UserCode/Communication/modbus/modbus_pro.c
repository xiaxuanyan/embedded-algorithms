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

//
enum { EX_FUNCTION = 1, EX_ADDRESS = 2, EX_VALUE = 3 };

//CRC-16/MODBUS版，反射多项式0xA001，向右移一位验证，低位开始
static uint16_t crc16(const uint8_t *data,uint16_t len)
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
                tx[3 + i / 8] |= (uint8_t)(1 << (i % 8));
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

















