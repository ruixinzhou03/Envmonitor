/**
  ******************************************************************************
  * @file    lsens.c
  * @brief   PF8 数字光敏(真实) + PA1 ADC 模拟量(SIM 开关)
  ******************************************************************************
  * @note    ADC 读数三步曲(阻塞式, F1 的标准姿势):
  *          ① HAL_ADC_Start     —— 软件触发一次转换
  *          ② HAL_ADC_PollForConversion —— 等转换完成(239.5拍采样 ≈ 20µs,
  *             阻塞等待含裕量 1ms, 远小于时间片, 不影响调度)
  *          ③ HAL_ADC_GetValue → HAL_ADC_Stop
  *          校准在 MX_ADC1_Init 的 USER CODE 区做了一次(上电一次即可)。
  ******************************************************************************
  */
#include "lsens.h"

#if (LSENS_ADC_SIMULATE == 0U)
#include "adc.h"          /* CubeMX 生成的: MX_ADC1_Init/hadc1 声明 */
#endif

void lsens_init(void)
{
    /* PF8 已由 CubeMX 配成 GPIO_Input(LIGHT_DIG)—— 这里不做重复初始化,
     * 驱动只负责读。ADC 同理(MX_ADC1_Init 在 main 里已调)。 */
}

#if (LSENS_ADC_SIMULATE == 1U)
/* 模拟量: 24 小时节奏的照度慢漂移(演示+给 M8 报警阈值喂数据)。
 * 用 HAL_GetTick 折算"虚拟小时", 8s 走完一个虚拟昼夜:
 *   白天(06~18 虚拟时): 2800~4000 高位缓变
 *   夜晚: 200~800 低位缓变
 * 200ms 一采, 每次都有微小变化, 页面看得到"活的数据"。 */
static uint16_t lsens_sim_adc(uint32_t now_ms)
{
    uint32_t vhour = ((now_ms / 8000U) % 24U) * 100U;   /* 虚拟时×100: 0..2300 */
    uint32_t sub   = now_ms % 8000U;                     /* 时内相位 0..7999 */

    if ((vhour >= 600U) && (vhour < 1800U))
    {
        /* 白天: 2800 + 正弦缓变(相位折算) */
        return (uint16_t)(2800U + (sub * 1200UL) / 8000UL);
    }
    else
    {
        /* 夜晚: 800 - 缓降到 200 (200~800) */
        return (uint16_t)(800U - (sub * 75UL) / 1000UL);
    }
}
#endif

void lsens_read(uint16_t *adc_raw, uint8_t *dig)
{
    /* ---- 数字路: 真硬件, 永远实测 ---- */
    *dig = (uint8_t)(HAL_GPIO_ReadPin(LIGHT_DIG_GPIO_Port, LIGHT_DIG_Pin)
                     == GPIO_PIN_SET);

    /* ---- 模拟路 ---- */
#if (LSENS_ADC_SIMULATE == 1U)
    *adc_raw = lsens_sim_adc(HAL_GetTick());
#else
    (void)HAL_ADC_Start(&hadc1);
    if (HAL_ADC_PollForConversion(&hadc1, 1U) == HAL_OK)
    {
        *adc_raw = (uint16_t)HAL_ADC_GetValue(&hadc1);
    }
    else
    {
        *adc_raw = 0U;                     /* 超时: 交给上层陈旧检测 */
    }
    (void)HAL_ADC_Stop(&hadc1);
#endif
}

uint8_t lsens_adc_is_sim(void)
{
    return LSENS_ADC_SIMULATE;
}
