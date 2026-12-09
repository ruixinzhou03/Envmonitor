/**
  ******************************************************************************
  * @file    dht11.c
  * @brief   DHT11 单总线时序(真模式) + 三角波模拟(无传感器)
  ******************************************************************************
  * @note    DHT11 时序(数据手册, 必读 §7③ 的展开):
  *          主机起始: PG11 拉低 ≥18ms → 释放(靠板载 4.7K 上拉回高) 等 20~40µs
  *          传感器响应: 80µs 低 + 80µs 高("我要发数据了")
  *          40 位数据: 每位先 50µs 低, 再高电平 —— 高 26~28µs=0, 高 70µs=1
  *          5 字节: 湿度整/湿度小/温度整/温度小/校验和(前4字节和的低8位)
  *          DHT11 分辨率 1℃/1%RH(小数字节通常为 0); 两次读取间隔 ≥1s。
  *
  *          每一步等待都带超时(防无传感器时死等): 传感器不在总线上,
  *          释放后电平永远不按预期走 → 超时退出返回失败, 而不是卡死主循环。
  *          这就是"驱动必须对硬件缺席友好"。
  ******************************************************************************
  */
#include "dht11.h"

#if (DHT11_SIMULATE == 0U)
#include "delay_us.h"

#define DHT11_PORT      GPIOG
#define DHT11_PIN       GPIO_PIN_11
#define DHT11_TIMEOUT   100U      /* 超时判据(µs 级等待用循环计数, 见下) */

/* PG11 输出(推挽) / 输入(浮空—— 板上有 4.7K 上拉) */
static void dht11_pin_out(uint8_t level)
{
    GPIO_InitTypeDef g = { 0 };
    g.Pin = DHT11_PIN;
    g.Mode = GPIO_MODE_OUTPUT_PP;
    g.Speed = GPIO_SPEED_FREQ_HIGH;
    HAL_GPIO_Init(DHT11_PORT, &g);
    HAL_GPIO_WritePin(DHT11_PORT, DHT11_PIN,
                      level ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

static void dht11_pin_in(void)
{
    GPIO_InitTypeDef g = { 0 };
    g.Pin = DHT11_PIN;
    g.Mode = GPIO_MODE_INPUT;
    g.Pull = GPIO_NOPULL;          /* 板载 R27 4.7K 上拉, 勿再开内部上拉 */
    HAL_GPIO_Init(DHT11_PORT, &g);
}

static uint8_t dht11_pin_read(void)
{
    return (uint8_t)(HAL_GPIO_ReadPin(DHT11_PORT, DHT11_PIN) == GPIO_PIN_SET);
}

/* 等电平变为目标值, 带超时(µs): 返回 1=等到 0=超时 */
static uint8_t dht11_wait(uint8_t target, uint32_t us)
{
    uint32_t t = 0U;
    while (dht11_pin_read() != target)
    {
        delay_us(1U);
        t++;
        if (t > us)
        {
            return 0U;
        }
    }
    return 1U;
}

/* 读一个位: 已在"50µs 低"的起点, 判定后续高电平宽度(阈值 40µs: <40=0, >40=1) */
static uint8_t dht11_read_bit(uint8_t *bit)
{
    if (dht11_wait(1U, 60U) == 0U) return 0U;   /* 等低结束(≤50µs) */
    delay_us(40U);
    *bit = dht11_pin_read();                    /* 40µs 时: 0已回低, 1仍高 */
    if (dht11_wait(0U, 70U) == 0U) return 0U;   /* 等回低, 1 位最长 70µs */
    return 1U;
}
#endif /* DHT11_SIMULATE == 0 */

void dht11_init(void)
{
#if (DHT11_SIMULATE == 0U)
    __HAL_RCC_GPIOG_CLK_ENABLE();
    dht11_pin_out(1U);           /* 空闲态: 总线经上拉为高 */
#endif
    /* 模拟模式: 不碰任何 GPIO, "缺席硬件"也要缺席得干净 */
}

uint8_t dht11_is_sim(void)
{
    return DHT11_SIMULATE;
}

uint8_t dht11_read(int16_t *temp_x10, uint16_t *humi_x10)
{
#if (DHT11_SIMULATE == 1U)
    /* ---- 模拟模式: 三角波慢漂移 ----
     * 每次调用(2s 节拍)计数 +1; 120 拍一个周期(≈4 分钟):
     *   温度 23.0 → 29.0 → 23.0 (x10: 230 + tri, tri 0..60 三角)
     *   湿度 45.0 → 65.0 → 45.0 (x10: 450 + htri, htri 0..200 步进2)
     * 永远成功 —— 数据中枢的 valid 位恒置, 页面/报警/上报全链路可开发。 */
    static uint16_t s_cnt = 0U;
    uint16_t phase;
    uint16_t tri;

    s_cnt++;
    phase = (uint16_t)(s_cnt % 120U);
    tri   = (phase < 60U) ? phase : (uint16_t)(120U - phase);
    *temp_x10 = (int16_t)(230U + tri);

    phase = (uint16_t)((s_cnt * 7U) % 80U);
    tri   = (phase < 40U) ? (uint16_t)(phase * 5U) : (uint16_t)((80U - phase) * 5U);
    *humi_x10 = (uint16_t)(450U + tri);
    return 1U;
#else
    /* ---- 真模式: 标准单总线时序 ---- */
    uint8_t  dat[5] = { 0U, 0U, 0U, 0U, 0U };
    uint8_t  bit;
    uint8_t  i, j;
    uint16_t sum;

    /* 1) 起始: 拉低 20ms(>手册的 18ms 下限) */
    dht11_pin_out(0U);
    HAL_Delay(20U);
    dht11_pin_in();                            /* 释放总线 */

    /* 2) 等传感器响应: 20~40µs 后拉低 80µs 再拉高 80µs */
    if (dht11_wait(0U, 50U) == 0U)      return 0U;   /* 传感器没拉低 → 缺席 */
    if (dht11_wait(1U, 100U) == 0U)      return 0U;
    if (dht11_wait(0U, 100U) == 0U)      return 0U;   /* 响应高结束 → 进数据 */

    /* 3) 40 位: 高字节在前 */
    for (i = 0U; i < 5U; i++)
    {
        for (j = 0U; j < 8U; j++)
        {
            if (dht11_read_bit(&bit) == 0U)
            {
                return 0U;                      /* 任一位超时 = 整帧作废 */
            }
            dat[i] = (uint8_t)(dat[i] << 1) | bit;
        }
    }

    /* 4) 校验和: 前 4 字节和的低 8 位。不过 = 整帧丢弃(必读 §7③) */
    sum = (uint16_t)(dat[0] + dat[1] + dat[2] + dat[3]);
    if ((uint8_t)sum != dat[4])
    {
        return 0U;
    }

    /* 5) 原始字节 → ×10 整数(小数字节 DHT11 通常为 0, 仍按公式转换) */
    *humi_x10 = (uint16_t)(dat[0] * 10U + dat[1]);
    *temp_x10 = (int16_t)(dat[2] * 10U + dat[3]);
    return 1U;
#endif
}
