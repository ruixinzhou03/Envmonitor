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

/* ---- 映射表升级为二维: [物理键][短按/长按] → 键值 ----
 * M1 是一维(物理键→键值); M2 物理事件带上长短按属性 → 表多一个维度,
 * 但"翻译集中在一张表"的思想没变, 菜单对这一切毫无感知。
 * 想改手感只改这张表。KEY_VAL_NONE = 该组合无功能(input_push 前过滤)。
 * M6 补课: 长按不再统一 BACK —— KEY0~2 的长按改发 TURBO(加速档开关),
 * 由"当前页面/状态"决定语义: 编辑态=切加速, 浏览态仍可退页(各页自判);
 * WKUP 保留"任何时刻长按都返回"的产品惯例(带外逃生口)。 */
static const key_val_t s_map[KEY_PHY_NUM][2U] =
{
    /*                     短按           长按        */
    /* KEY0  */ { KEY_VAL_OK,      KEY_VAL_TURBO },
    /* KEY1  */ { KEY_VAL_DOWN,    KEY_VAL_TURBO },
    /* KEY2  */ { KEY_VAL_UP,      KEY_VAL_TURBO },
    /* WKUP  */ { KEY_VAL_BACK,    KEY_VAL_BACK }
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
    key_evt_t evt;
    key_val_t v;

    /* M1 唯一来源: 板载按键; 进阶时触摸/红外在这里各加一个收集循环 */
    while (key_get_event(&phy, &evt) != 0U)
    {
        v = s_map[phy][evt];            /* 二维查表: 键 × 事件 → 键值 */
        if (v != KEY_VAL_NONE)          /* 无功能的组合直接丢弃 */
        {
            input_push(v);
        }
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
