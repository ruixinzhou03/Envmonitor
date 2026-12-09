/**
  ******************************************************************************
  * @file    data.h
  * @brief   数据中枢类型定义(App层公共) —— 系统架构文档 §1.3/§4 的落地
  ******************************************************************************
  * @note    这不是"一个模块", 是全项目的数据模型:
  *          采集侧(App/sensor.c, 唯一写者)往里写;
  *          显示/报警/上报/记录都是读者, 互相不认识、互不依赖。
  *          加一个消费者(如 M+ 的 SD 记录) = 多一个 include, 零改动。
  *          传感器数据统一 ×10 整数化(25.3℃ 存 253): F103 无 FPU,
  *          软浮点又慢又大, 整数运算还绕开 printf 浮点坑(必读 §5)。
  ******************************************************************************
  */
#ifndef __DATA_H__
#define __DATA_H__

#include "main.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 传感器有效位掩码: 某传感器读取失败就清它的位, 页面显示 "--" */
#define ENV_VALID_TH   0x01U   /* 温湿度有效 */
#define ENV_VALID_LIGHT 0x02U   /* 光照有效   */
#define ENV_VALID_TIME 0x04U   /* 时间有效   */

/* 数据中枢: 环境数据的唯一真相来源 */
typedef struct
{
    uint32_t tick_ms;    /* 最后一次成功采集的时刻(HAL_GetTick) */
    int16_t  temp_x10;   /* 温度×10: 25.3℃ = 253 (支持负温度)   */
    uint16_t humi_x10;   /* 湿度×10: 56.4% = 564                */
    uint16_t light_raw;  /* 光照模拟量 0~4095 (M5)             */
    uint8_t  light_dig;  /* 光照数字量 0暗/1亮 (M5, PF8)        */
    uint8_t  valid;      /* ENV_VALID_xxx 掩码                  */
} env_data_t;

#ifdef __cplusplus
}
#endif

#endif /* __DATA_H__ */
