/**
  ******************************************************************************
  * @file    rtc_time.h
  * @brief   RTC 实时时钟(Bsp层) —— 秒计数器读写 + 软件日历换算
  ******************************************************************************
  * @note    文件名为什么叫 rtc_time 而不是 rtc: CubeMX 生成物里已有
  *          Core/Src/rtc.c + Core/Inc/rtc.h(MX_RTC_Init/hrtc, 必须共存),
  *          同名会导致 include 搜索与 .o 重名双重冲突(2026-12-08 实际踩坑),
  *          Bsp 侧一律带后缀让名。
  *          F103 的 RTC 真相(必读 §7⑤): 没有硬件日历, 本质是 32 位秒计数器,
  *          每秒 +1(LSE 32768Hz 经预分频得 1Hz, CubeMX 已配好)。
  *          年月日时分秒 = 本文件用"天数编码"算法从秒数算出来的纯软件。
  *
  *          备份域与"断电不丢"(M3 的两条路, 代码自动诊断):
  *            计数器住在备份域: 板上 VBAT 有纽扣电池 → 断电继续走时;
  *            没电池 → 断电失忆。区分手段: 备份寄存器 BKP_DR1 存魔数 0x5A5A,
  *            上电读到魔数 = 时间有效; 读不到 = 首次上电或电池没电 → 从
  *            默认时间 2026-01-01 00:00 起跑("一眼假"的诚实默认值)
  *            + 标记"未设时"(主页提示, 去设置页设一次)。
  *
  *          本文件只管时间本身, 不知道"主页"的存在 —— 显示是 App/menu.c 的事。
  *          依赖 CubeMX: LSE + RTC Clock Source + MX_RTC_Init()(已生成)。
  ******************************************************************************
  */
#ifndef __RTC_TIME_H__
#define __RTC_TIME_H__

/* 注意守卫名必须是 RTC_TIME 而非 RTC: 若与 Core/Inc/rtc.h 的守卫同名,
   两个头同时被包含时第二个会被预处理静默跳过 → 声明丢失, 编译报错 */

#include "main.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 日历时间(软件换算的产物) */
typedef struct
{
    uint16_t year;    /* 2000~2099 */
    uint8_t  month;   /* 1~12 */
    uint8_t  day;     /* 1~31 */
    uint8_t  hour;    /* 0~23 */
    uint8_t  minute;  /* 0~59 */
    uint8_t  second;  /* 0~59 */
    uint8_t  weekday; /* 0=周日 1~6=周一~周六 */
} rtc_dt_t;

/* 备份寄存器存魔数(F1 有 10 个 BKP_DR, 用 1 号; 直接 BKP->DR1 寄存器访问) */
#define RTC_MAGIC        0x5A5AU

void      rtc_service(void);     /* 主循环喂(500ms 自限): 刷新缓存的时间结构体 */
const rtc_dt_t *rtc_get(void);    /* 读缓存时间(主循环随时读, 不碰硬件) */
uint8_t   rtc_time_valid(void);   /* 1=时间可信(备份域有魔数) 0=需设时 */
void      rtc_set(const rtc_dt_t *dt);  /* 设时(设置页用): 换算成秒数写进计数器+写魔数 */

#ifdef __cplusplus
}
#endif

#endif /* __RTC_TIME_H__ */
