/**
  ******************************************************************************
  * @file    key.h
  * @brief   板载按键驱动(Bsp层) —— 扫描 + 消抖 + 长短按状态机
  ******************************************************************************
  * @note    分层: 本文件只认识"物理按键"(KEY0/1/2/WKUP)和电平,
  *          不知道"确认/返回"这些业务键值 —— 那是 App/input.c 的映射工作。
  *
  *          M2 状态机(长短按, 20ms 一拍):
  *            IDLE ──连续2拍按下电平──→ PRESSED(开始按住计时)
  *                     ↑                    │          │
  *                     │                松手│          │按满30拍(600ms)
  *                     │                    ▼          ▼
  *                     └──── 短按事件 ←── RELEASED   LONG(只发一次)
  *          长按在按满瞬间触发(不等松手, 手感即时); 长按后松手不再补发短按。
  *          计数用"拍数"而非 HAL_GetTick 差值: 主循环偶尔卡一拍,
  *          计时跟着慢一拍, 不会把长按错杀成短按(嵌入式手感细节)。
  *
  *          接口从 M1 的"返回键号"升级为"出参填键号+事件":
  *          零拷贝惯用法(比返回结构体少一次赋值), 事件类型可扩展。
  ******************************************************************************
  */
#ifndef __KEY_H__
#define __KEY_H__

#include "main.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 物理按键编号(顺序与 key.c 的 s_keys 表一一对应) */
typedef enum
{
    KEY_PHY_KEY0 = 0,   /* PE4 */
    KEY_PHY_KEY1,       /* PE3 */
    KEY_PHY_KEY2,       /* PE2 */
    KEY_PHY_WKUP,       /* PA0 */
    KEY_PHY_NUM         /* 哨兵: 按键总数 */
} key_phy_t;

/* 事件类型(M3+ 想加"按住连发"时在此扩展, 如 KEY_EVT_REPEAT) */
typedef enum
{
    KEY_EVT_SHORT = 0,  /* 短按: 按下后在阈值内松手 */
    KEY_EVT_LONG        /* 长按: 按住满 600ms 的瞬间触发, 只发一次 */
} key_evt_t;

/* 状态机的四个状态(key_row_t.state 的取值) */
#define KEY_ST_IDLE      0U   /* 松开: 等待按下电平 */
#define KEY_ST_PRESSED   1U   /* 已确认按下: 计时中(可能短按) */
#define KEY_ST_LONG      2U   /* 已触长按事件: 等松手, 期间不再发事件 */
#define KEY_ST_RELEASED  3U   /* PRESSED 状态下松手: 发一个短按事件后回 IDLE */

void    key_scan(void);       /* 主循环每圈喂一次(内部自限 20ms 节拍) */
uint8_t key_get_event(key_phy_t *key, key_evt_t *evt);  /* 取事件; 1=取到 0=空 */

#ifdef __cplusplus
}
#endif

#endif /* __KEY_H__ */
