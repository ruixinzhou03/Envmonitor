/**
  ******************************************************************************
  * @file    input.h
  * @brief   输入抽象层(App层) —— 各种来源统一成"键值"喂给菜单
  ******************************************************************************
  * @note    菜单只认 KEY_VAL_*, 不关心它来自板载按键/触摸(进阶)/红外(进阶)。
  *          加一种输入源 = input_process() 里加一个来源分支,
  *          菜单和页面代码一行不改 —— 这就是输入抽象的价值(架构文档 §5)。
  *          M1: 唯一来源是板载按键; 物理键→键值的映射表见 input.c 顶部。
  ******************************************************************************
  */
#ifndef __INPUT_H__
#define __INPUT_H__

#include "main.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 统一键值(菜单的世界里只有这几个"方向") */
typedef enum
{
    KEY_VAL_NONE = 0,
    KEY_VAL_UP,      /* 上一项 */
    KEY_VAL_DOWN,    /* 下一项 */
    KEY_VAL_OK,      /* 确认/进入 */
    KEY_VAL_BACK,    /* 返回/退出 */
    KEY_VAL_TURBO    /* 加速档开关(M2 承诺、M6 补课: 编辑态长按=切±1/±10) */
} key_val_t;

void      input_process(void);    /* 主循环喂: 收集所有来源的原始事件 → 键值入队 */
key_val_t input_get_key(void);    /* 菜单取走一个键值(先进先出); KEY_VAL_NONE = 空 */

#ifdef __cplusplus
}
#endif

#endif /* __INPUT_H__ */
