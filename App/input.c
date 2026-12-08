/**
  ******************************************************************************
  * @file    input.c
  * @brief   输入抽象: 物理按键事件 → 统一键值队列
  ******************************************************************************
  * @note    两件事:
  *          ① 映射表 s_map —— 物理键到键值的唯一翻译处(改按键手感只改这张表);
  *          ② 8 格环形队列 —— 主循环一拍内可能攒多个事件, 菜单慢慢取。
  *          队列满则丢弃新事件(人手按不过来 8 个, 别为罕见场景加复杂度)。
  ******************************************************************************
  */
#include "input.h"
#include "key.h"

/* ---- 物理键 → 键值 映射表(下标顺序 = key_phy_t, 改手感只改这张表) ---- */
static const key_val_t s_map[KEY_PHY_NUM] =
{
    KEY_VAL_OK,     /* KEY_PHY_KEY0 : 确认   */
    KEY_VAL_DOWN,   /* KEY_PHY_KEY1 : 下一个 */
    KEY_VAL_UP,     /* KEY_PHY_KEY2 : 上一个 */
    KEY_VAL_BACK    /* KEY_PHY_WKUP : 返回   */
};

#define INPUT_Q_LEN  8U                /* 环形队列容量 */
static key_val_t s_q[INPUT_Q_LEN];
static uint8_t   s_head = 0U;         /* 读位置 */
static uint8_t   s_tail = 0U;         /* 写位置 */

/* 内部: 键值入队(满则丢弃) */
static void input_push(key_val_t v)
{
    uint8_t next = (uint8_t)((s_tail + 1U) % INPUT_Q_LEN);

    if (next != s_head)               /* next 追上 head = 满 */
    {
        s_q[s_tail] = v;
        s_tail = next;
    }
}

void input_process(void)
{
    key_phy_t phy;

    /* M1 唯一来源: 板载按键; 进阶时触摸/红外在这里各加一个收集循环 */
    while ((phy = key_get_event()) != KEY_PHY_NUM)
    {
        input_push(s_map[phy]);
    }
}

key_val_t input_get_key(void)
{
    key_val_t v = KEY_VAL_NONE;

    if (s_head != s_tail)
    {
        v = s_q[s_head];
        s_head = (uint8_t)((s_head + 1U) % INPUT_Q_LEN);
    }
    return v;
}
