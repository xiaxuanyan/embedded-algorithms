//
// Created by 15902 on 2026/11/29.
//

#ifndef MODBUS_MODBUS_PRO_H
#define MODBUS_MODBUS_PRO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { MB_RTU_ADU_MAX = 256, MB_POINT_COUNT = 100 };

/* PDU 地址从 0 开始。位表每点一个字节，0 为关，非 0 为开。 */
typedef struct {
    uint8_t address;
    uint8_t coils[MB_POINT_COUNT];
    uint8_t discrete_inputs[MB_POINT_COUNT];
    uint16_t input_registers[MB_POINT_COUNT];
    uint16_t holding_registers[MB_POINT_COUNT];
} mb_slave_t;

typedef enum {
    MB_REPLY,              /* tx 中有完整的正常响应或异常响应 */
    MB_IGNORED,            /* 丢弃，无响应 */
    MB_BROADCAST_APPLIED,  /* 广播写入成功，无响应 */
    MB_TX_TOO_SMALL,       /* 本机发送容量不足，本次写入未执行 */
    MB_INVALID_ARGUMENT
} mb_status_t;

typedef struct {
    mb_status_t status;
    size_t tx_len;         /* 仅 MB_REPLY 时非零，包含 CRC */
} mb_result_t;

#endif //MODBUS_MODBUS_PRO_H
