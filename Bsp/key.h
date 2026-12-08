/**
  ******************************************************************************
  * @file    key.h
  * @brief   板载按键驱动(Bsp层) —— 扫描 + 计数消抖 + "按下"事件
  ******************************************************************************
  * @note    分层: 本文件只认识"物理按键"(KEY0/1/2/WKUP)和电平,
  *          不知道"确认/返回"这些业务键值 —— 那是 App/input.c 的映射工作。
  *          M1 版本只产出"按下沿"事件; M2 将保持本接口不变,
  *          内部升级为"长短按状态机"(按住计时)。
  *          依赖 CubeMX 配置(M0 已配): KEY0=PE4/KEY1=PE3/KEY2=PE2
  *          (内部上拉, 按下为低), KEY_UP=PA0(内部下拉, 按下为高)。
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
    KEY_PHY_NUM         /* 哨兵: 既当"无事件"返回值, 又当数量 */
} key_phy_t;

void      key_scan(void);       /* 主循环每圈喂一次(内部自限 20ms 节拍) */
key_phy_t key_get_event(void);  /* 取走一个"按下"事件; 返回 KEY_PHY_NUM = 没有 */

#ifdef __cplusplus
}
#endif

#endif /* __KEY_H__ */
