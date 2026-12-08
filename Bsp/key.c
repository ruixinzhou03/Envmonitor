/**
  ******************************************************************************
  * @file    key.c
  * @brief   按键扫描: 20ms 采样 + 计数消抖 → "按下"事件
  ******************************************************************************
  * @note    消抖思路(计数式, 非阻塞 —— 必读 §7②):
  *          连续 KEY_DEBOUNCE_N 拍采到"按下电平"才判定为按下;
  *          判定瞬间 pending 置位(事件), 等主循环来取;
  *          松开即清计数。全程无 delay, 主循环调用不卡顿。
  *          本驱动纯轮询, 与消费者同在主循环上下文 → 不需要 volatile。
  *          M2 预告: "按下沿"升级为长短按 —— 在本文件加"按住时长计时",
  *          key.h 扩展事件类型; input.c 的映射表一行不用动。
  ******************************************************************************
  */
#include "key.h"

#define KEY_DEBOUNCE_N  2U    /* 连续2拍(=40ms)同电平才认 —— 这个数就是手感 */

typedef struct
{
    GPIO_TypeDef *port;
    uint16_t      pin;
    GPIO_PinState active;     /* "按下"对应的电平(KEY0~2为低, WKUP为高) */
    uint8_t       cnt;        /* 连续采到按下电平的次数 */
    uint8_t       pressed;    /* 消抖后的稳定状态: 1=按着 */
    uint8_t       pending;    /* 1=有按下事件待取走 */
} key_row_t;

static key_row_t s_keys[KEY_PHY_NUM] =
{
    { KEY0_GPIO_Port,   KEY0_Pin,   GPIO_PIN_RESET, 0U, 0U, 0U },
    { KEY1_GPIO_Port,   KEY1_Pin,   GPIO_PIN_RESET, 0U, 0U, 0U },
    { KEY2_GPIO_Port,   KEY2_Pin,   GPIO_PIN_RESET, 0U, 0U, 0U },
    { KEY_UP_GPIO_Port, KEY_UP_Pin, GPIO_PIN_SET,   0U, 0U, 0U },
};

void key_scan(void)
{
    static uint32_t s_last = 0U;      /* 上次采样时刻 */
    uint32_t now = HAL_GetTick();
    uint8_t  i;

    if ((now - s_last) < 20U)        /* 自限 20ms 节拍(全项目时间片模板) */
    {
        return;
    }
    s_last = now;

    for (i = 0U; i < (uint8_t)KEY_PHY_NUM; i++)
    {
        key_row_t *k = &s_keys[i];

        if (HAL_GPIO_ReadPin(k->port, k->pin) == k->active)   /* 采到按下电平 */
        {
            if (k->pressed == 0U)    /* 还没判定为按住 → 消抖计数 */
            {
                if (k->cnt < 0xFFU)
                {
                    k->cnt++;
                }
                if (k->cnt >= KEY_DEBOUNCE_N)
                {
                    k->pressed = 1U;
                    k->pending = 1U;   /* 产生一次"按下"事件 */
                }
            }
        }
        else                          /* 松开电平 → 复位 */
        {
            k->cnt     = 0U;
            k->pressed = 0U;
        }
    }
}

key_phy_t key_get_event(void)
{
    uint8_t i;

    for (i = 0U; i < (uint8_t)KEY_PHY_NUM; i++)
    {
        if (s_keys[i].pending != 0U)
        {
            s_keys[i].pending = 0U;
            return (key_phy_t)i;
        }
    }
    return KEY_PHY_NUM;               /* 无事件 */
}
