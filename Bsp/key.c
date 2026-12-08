/**
  ******************************************************************************
  * @file    key.c
  * @brief   按键扫描: 20ms 采样 + 消抖 + 长短按状态机(非阻塞)
  ******************************************************************************
  * @note    状态机全景(key.h 顶部有图):
  *          IDLE:      采到按下电平 → 消抖计数; 计满 2 拍 → PRESSED(计时清零)
  *          PRESSED:   按住计时每拍 +1; 满 LONG_TICKS → 发长按事件, 进 LONG
  *                     中途松手 → 发短按事件, 回 IDLE
  *          LONG:      长按已发, 等松手(期间不发任何事件) → 回 IDLE
  *          RELEASED:  (保留状态位, 当前由 PRESSED 分支直接发短按回 IDLE ——
  *                     状态名留在头文件里当文档, 实现取最简路径)
  *
  *          消抖计数器与按住计时器分开(debounce_cnt / hold_cnt):
  *          消抖管"是不是真的按了", 计时管"按了多久", 两件事两把尺。
  *          全程无 delay; 纯轮询与消费者同上下文 → 不需要 volatile。
  ******************************************************************************
  */
#include "key.h"

#define KEY_DEBOUNCE_N  2U    /* 连续2拍(=40ms)同电平才认 —— 这个数就是手感 */
#define KEY_LONG_TICKS  30U   /* 长按阈值: 30拍 × 20ms = 600ms */

typedef struct
{
    /* 配置(常量, 建表时填) */
    GPIO_TypeDef *port;
    uint16_t      pin;
    GPIO_PinState active;     /* "按下"对应的电平(KEY0~2为低, WKUP为高) */
    /* 状态机运行时 */
    uint8_t       state;      /* KEY_ST_* */
    uint8_t       debounce;   /* 消抖计数: 连续采到按下电平的拍数 */
    uint8_t       hold;      /* 按住时长(拍) */
    uint8_t       pending;    /* 1=有事件待取; 事件类型在 pending_evt */
    key_evt_t     pending_evt;/* 待取走的事件类型 */
} key_row_t;

static key_row_t s_keys[KEY_PHY_NUM] =
{
    /* port              pin          active          state db hold pend evt */
    { KEY0_GPIO_Port,   KEY0_Pin,   GPIO_PIN_RESET,
      KEY_ST_IDLE, 0U, 0U, 0U, KEY_EVT_SHORT },
    { KEY1_GPIO_Port,   KEY1_Pin,   GPIO_PIN_RESET,
      KEY_ST_IDLE, 0U, 0U, 0U, KEY_EVT_SHORT },
    { KEY2_GPIO_Port,   KEY2_Pin,   GPIO_PIN_RESET,
      KEY_ST_IDLE, 0U, 0U, 0U, KEY_EVT_SHORT },
    { KEY_UP_GPIO_Port, KEY_UP_Pin, GPIO_PIN_SET,
      KEY_ST_IDLE, 0U, 0U, 0U, KEY_EVT_SHORT },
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
        uint8_t down = (uint8_t)(HAL_GPIO_ReadPin(k->port, k->pin) == k->active);

        switch (k->state)
        {
            case KEY_ST_IDLE:                     /* ---- 松开: 盯"按下" ---- */
                if (down != 0U)
                {
                    if (k->debounce < 0xFFU)
                    {
                        k->debounce++;
                    }
                    if (k->debounce >= KEY_DEBOUNCE_N)
                    {
                        k->state  = KEY_ST_PRESSED;   /* 消抖过关, 确认按下 */
                        k->hold   = 0U;                /* 从这一拍开始计时 */
                        k->debounce = 0U;
                    }
                }
                else
                {
                    k->debounce = 0U;                 /* 抖动: 计数清零重来 */
                }
                break;

            case KEY_ST_PRESSED:                  /* ---- 按住: 计时裁决 ---- */
                if (down != 0U)
                {
                    if (k->hold < 0xFFU)
                    {
                        k->hold++;
                    }
                    if (k->hold >= KEY_LONG_TICKS)    /* 按满 600ms 的瞬间 */
                    {
                        k->pending     = 1U;
                        k->pending_evt = KEY_EVT_LONG;
                        k->state       = KEY_ST_LONG; /* 等松手, 不再发事件 */
                    }
                }
                else                                /* 阈值内松手 = 短按 */
                {
                    k->pending     = 1U;
                    k->pending_evt = KEY_EVT_SHORT;
                    k->state       = KEY_ST_IDLE;
                }
                break;

            case KEY_ST_LONG:                     /* ---- 长按已发: 等松手 ---- */
                if (down == 0U)
                {
                    k->state = KEY_ST_IDLE;           /* 回松开, 本轮结束 */
                }
                break;

            default:                              /* 防御: 不会到这 */
                k->state = KEY_ST_IDLE;
                break;
        }
    }
}

uint8_t key_get_event(key_phy_t *key, key_evt_t *evt)
{
    uint8_t i;

    for (i = 0U; i < (uint8_t)KEY_PHY_NUM; i++)
    {
        if (s_keys[i].pending != 0U)
        {
            s_keys[i].pending = 0U;
            *key = (key_phy_t)i;
            *evt = s_keys[i].pending_evt;
            return 1U;                          /* 取到一个 */
        }
    }
    return 0U;                                   /* 空 */
}
