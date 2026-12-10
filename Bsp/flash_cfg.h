/**
  ******************************************************************************
  * @file    flash_cfg.h
  * @brief   配置持久化(Bsp层) —— 内部 FLASH 最后一页, 模拟 EEPROM
  ******************************************************************************
  * @note    F103ZET6: 512KB Flash, 页大小 2KB, 共 256 页。
  *          配置放最后一页: 0x0807F800 (页 255)。
  *          .map 实测(2026-12-10): 程序占用到 0x08004C20(约19KB),
  *          离配置页有 505KB 空旷地带 —— 安全距离写进验收记录。
  *
  *          ★ 为什么"先擦后写": NOR Flash 物理只能 1→0(编程), 0→1(擦除)
  *          只能整页进行。写入前必擦整页(2KB), 半字(16位)为编程单位。
  *          ★ 寿命: 每页约 1 万次擦写。策略: 只在配置真的变了且用户退出
  *          设置页时写一次 —— 绝不周期写(必读 §7⑥ 的"慢性自杀")。
  *
  *          配置结构三重保险: magic(认出"这页是我们写的") + version(格式
  *          升级时老数据不当新格式硬拆) + crc(写到一半断电的残页兜底)。
  *          任一不过 = 当作没有, 写默认值 —— "首次上电"和"数据损坏"
  *          共用同一个出口, 代码只有一条路径。
  ******************************************************************************
  */
#ifndef __FLASH_CFG_H__
#define __FLASH_CFG_H__

#include "main.h"

#ifdef __cplusplus
extern "C" {
#endif

#define FLASH_CFG_PAGE_ADDR  0x0807F800U   /* 最后一页起始地址 */

/* 阈值配置(env_data 的姊妹结构, alarm/report 都读它)
 * ★ packed: 结构体必须 1 字节紧凑 —— 内存布局=FLASH 布局=CRC 覆盖范围,
 * 三方完全一致。不 packed 的话编译器在两个 uint8_t 后可能插 padding,
 * CRC 算的内存和写进 FLASH 的字节对不齐(2026-12-10 真板踩坑:
 * 断电丢配置+上电判页非法)。packed 后 sizeof=20, 偶数, 半字编程安全。 */
typedef struct __attribute__((packed))
{
    uint16_t magic;       /* 0xA55A: "这页是 EnvMonitor 写的"          */
    uint16_t version;     /* 配置格式版本, 加字段时 +1                  */
    int16_t  temp_high_x10;   /* 温度报警上限 ×10 (如 280 = 28.0℃)     */
    int16_t  temp_low_x10;    /* 温度报警下限 ×10                        */
    uint16_t humi_high_x10;   /* 湿度报警上限 ×10                        */
    uint16_t light_low_raw;   /* 光照下限(ADC原始值, 低于=暗)            */
    uint8_t  report_en;       /* 串口上报开关(M7用, 先占位)              */
    uint8_t  beep_en;         /* 报警声音开关(M8用, 先占位)              */
    uint16_t crc;             /* 对前面所有字节做 CRC16(自校验)          */
} cfg_t;

void        flash_cfg_init(void);      /* 上电: 读页→校验→可用或写默认 */
const cfg_t *cfg_get(void);            /* 读者(alarm/report/菜单)取配置 */
void        cfg_set_dirty(void);       /* 设置页改了值: 只改内存+标脏 */
void        flash_cfg_flush(void);     /* 真的有改动才写页(脏标志清零) */

/* 设置页应用阈值用: 四个阈值一次更新(值没变不写) */
void cfg_apply_thresholds(int16_t th_hi, int16_t th_lo,
                          uint16_t hum_hi, uint16_t li_lo);

#ifdef __cplusplus
}
#endif

#endif /* __FLASH_CFG_H__ */
