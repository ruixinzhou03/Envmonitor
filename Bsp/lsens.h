/**
  ******************************************************************************
  * @file    lsens.h
  * @brief   光照双路驱动(Bsp层) —— 板载数字光敏 PF8 + ADC 模拟量 PA1
  ******************************************************************************
  * @note    两路光(原理图实锤):
  *          ① 数字路(真实): LS1 光敏 → 1K → PF8, 只读亮/暗电平。
  *             照度→电平方向以真板实测为准(M5 验收时手遮/手电照定语义)。
  *          ② 模拟路(当前无实物): P10 排针 STM_ADC 脚 = PA1 = ADC12_IN1,
  *             光敏模块的 AO 接上去就是 0~4095 连续值。没有模块 →
  *             LSENS_ADC_SIMULATE=1: 模拟一个白天/夜晚慢漂移值(标注 SIM)。
  *             捡到模块后改 0 即出真数据。
  *
  *          文件名 lsens 不叫 adc: CubeMX 已生成 Core/Src/adc.c(MX_ADC1_Init),
  *          同名撞车是 M3 踩过的坑(rtc), 命名纪律一以贯之。
  ******************************************************************************
  */
#ifndef __LSENS_H__
#define __LSENS_H__

#include "main.h"

#ifdef __cplusplus
extern "C" {
#endif

#define LSENS_ADC_SIMULATE  1U      /* 1=PA1 模拟量用模拟数据 0=真读 ADC */

void    lsens_init(void);                     /* PF8 方向设置(ADC 归 CubeMX Init) */
void    lsens_read(uint16_t *adc_raw, uint8_t *dig);  /* 一次读两路 */
uint8_t lsens_adc_is_sim(void);                 /* 1=模拟量当前是 SIM(标签用) */

#ifdef __cplusplus
}
#endif

#endif /* __LSENS_H__ */
