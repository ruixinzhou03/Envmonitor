/**
  ******************************************************************************
  * @file    delay_us.c
  * @brief   DWT CYCCNT 微秒延时
  ******************************************************************************
  * @note    开启流程(每次上电一次): DEMCR 的 TRCENA 放行 → CYCCNT 清零 →
  *          CTRL 的 CYCCNTENA 点亮。之后 CYCCNT 以内核频率(72MHz)自增。
  *          忙等用"差值"判断而非绝对值: CYCCNT 是 32 位自由跑的计数器,
  *          差值法在回卷时也正确 —— 和 HAL_GetTick 时间片同一个思路。
  ******************************************************************************
  */
#include "delay_us.h"

void delay_us(uint32_t us)
{
    uint32_t start;
    uint32_t ticks;

    /* 上电首次调用时初始化 DWT(此后重复使能无副作用) */
    if ((DWT->CTRL & DWT_CTRL_CYCCNTENA_Msk) == 0U)
    {
        CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;   /* 放行 DWT */
        DWT->CYCCNT = 0U;                                  /* 计数清零 */
        DWT->CTRL  |= DWT_CTRL_CYCCNTENA_Msk;             /* 开始计数 */
    }

    start = DWT->CYCCNT;
    ticks = us * (SystemCoreClock / 1000000U);   /* 72 拍/µs(时钟若改这里自动跟) */

    while ((DWT->CYCCNT - start) < ticks)
    {
        /* 忙等: DHT11 时序需要, 最长 ~80µs, 不影响调度 */
    }
}
