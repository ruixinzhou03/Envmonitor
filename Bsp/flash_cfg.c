/**
  ******************************************************************************
  * @file    flash_cfg.c
  * @brief   内部 FLASH 页编程: 配置的读/校验/默认值/延时落盘
  ******************************************************************************
  * @note    读写流程(全部走 HAL, 无手写等待):
  *          写: Unlock → 整页擦除 → 逐半字编程(结构体按16位切) → Lock
  *          读: 直接指针解引用 —— FLASH 是内存映射的, 读就是读内存,
  *          不需要任何外设操作(和 W25Q128 要发命令完全不同!)。
  *          擦写期间 CPU 取指停顿几毫秒(RM0008), 本系统无硬实时任务,
  *          且发生在"退出设置页"这种用户不敏感的时刻 —— 可接受。
  ******************************************************************************
  */
#include "flash_cfg.h"
#include <string.h>
#include <stdio.h>      /* 调试输出: init/写页失败必须可见(2026-12-10 排障加) */

#define CFG_MAGIC     0xA55AU
#define CFG_VERSION   1U

static cfg_t   s_cfg;                 /* 内存里的活动配置(读者读它) */
static uint8_t s_dirty = 0U;          /* 1=内存配置与 FLASH 不一致 */

/* ---------------- CRC16-CCITT(查表版太重, 用逐位精简版) ----------------
 * 多项式 0x1021, 初值 0。速度无所谓 —— 只在开机/写页时算几十字节。 */
static uint16_t cfg_crc16(const uint8_t *p, uint32_t len)
{
    uint16_t crc = 0U;
    uint32_t i;
    uint8_t  b;

    for (i = 0U; i < len; i++)
    {
        crc ^= (uint16_t)((uint16_t)p[i] << 8);
        for (b = 0U; b < 8U; b++)
        {
            if ((crc & 0x8000U) != 0U)
            {
                crc = (uint16_t)((crc << 1) ^ 0x1021U);
            }
            else
            {
                crc = (uint16_t)(crc << 1);
            }
        }
    }
    return crc;
}

/* 读出的页是否合法(magic + version + crc 三重保险) */
static uint8_t cfg_page_valid(const cfg_t *p)
{
    uint16_t crc_calc;
    uint32_t crc_len;

    if (p->magic != CFG_MAGIC)
    {
        return 0U;
    }
    if (p->version != CFG_VERSION)
    {
        return 0U;                    /* 老版本格式: 不硬拆, 走默认值 */
    }
    /* CRC 覆盖结构体到 crc 字段之前的全部字节 */
    crc_len = (uint32_t)((uint8_t *)&p->crc - (uint8_t *)p);
    crc_calc = cfg_crc16((const uint8_t *)p, crc_len);
    return (uint8_t)(crc_calc == p->crc);
}

static void cfg_set_defaults(cfg_t *c)
{
    memset(c, 0, sizeof(*c));
    c->magic         = CFG_MAGIC;
    c->version       = CFG_VERSION;
    c->temp_high_x10 = 280;           /* 28.0℃ */
    c->temp_low_x10  = 100;           /* 10.0℃ */
    c->humi_high_x10 = 800;           /* 80.0% */
    c->light_low_raw = 800U;          /* ADC < 800 视为"过暗" */
    c->report_en     = 1U;
    c->beep_en       = 1U;
}

/* 写一页: 解锁→擦→编→锁。页擦 ~20-40ms(HAL 自旋等待), 失败必报告 ——
 * 擦除静默失败会让后续编程落空, 下次上电读到 0xFFFF, 现象就是"没存住"。 */
static void cfg_write_page(const cfg_t *c)
{
    FLASH_EraseInitTypeDef erase;
    uint32_t               page_err = 0U;
    const uint16_t        *src = (const uint16_t *)c;
    uint32_t               addr = FLASH_CFG_PAGE_ADDR;
    uint32_t               i;
    HAL_StatusTypeDef      st;

    (void)HAL_FLASH_Unlock();

    erase.TypeErase   = FLASH_TYPEERASE_PAGES;
    erase.PageAddress = FLASH_CFG_PAGE_ADDR;
    erase.NbPages     = 1U;
    st = HAL_FLASHEx_Erase(&erase, &page_err);
    if ((st != HAL_OK) || (page_err != 0xFFFFFFFFU))
    {
        printf("[CFG] erase FAIL st=%d page_err=0x%08lX\r\n",
               (int)st, (unsigned long)page_err);
        (void)HAL_FLASH_Lock();
        return;                      /* 擦都没擦成, 写了也是白写 */
    }

    /* 按半字编程: packed 保证无 padding, sizeof 必为偶数 */
    for (i = 0U; i < sizeof(cfg_t); i += 2U)
    {
        st = HAL_FLASH_Program(FLASH_TYPEPROGRAM_HALFWORD, addr, *src);
        if (st != HAL_OK)
        {
            printf("[CFG] program FAIL @0x%08lX st=%d\r\n",
                   (unsigned long)addr, (int)st);
            break;
        }
        src++;
        addr += 2U;
    }

    (void)HAL_FLASH_Lock();
}

/* ---------------- 对外接口 ---------------- */

void flash_cfg_init(void)
{
    const cfg_t *in_flash = (const cfg_t *)FLASH_CFG_PAGE_ADDR;

    if (cfg_page_valid(in_flash) != 0U)
    {
        /* 页里是合法配置 → 装进内存使用 */
        memcpy(&s_cfg, in_flash, sizeof(cfg_t));
        printf("[CFG] loaded (T %d.%d/%d.%d)\r\n",
               (int)(s_cfg.temp_high_x10 / 10), (int)(s_cfg.temp_high_x10 % 10),
               (int)(s_cfg.humi_high_x10 / 10), (int)(s_cfg.humi_high_x10 % 10));
    }
    else
    {
        /* 首次上电 / 残页 / 老版本 → 默认值, 并顺手写回 FLASH
           (省得每次开机都判默认分支; 这里写一次也在寿命预算内) */
        printf("[CFG] page invalid, writing defaults\r\n");
        cfg_set_defaults(&s_cfg);
        cfg_write_page(&s_cfg);
    }
    s_dirty = 0U;
}

const cfg_t *cfg_get(void)
{
    return (const cfg_t *)&s_cfg;
}

void cfg_set_dirty(void)
{
    s_dirty = 1U;
}

void flash_cfg_flush(void)
{
    if (s_dirty != 0U)
    {
        /* 写页前重算 CRC: 覆盖到 s_cfg.crc 之前的字节 */
        uint32_t crc_len = (uint32_t)((uint8_t *)&s_cfg.crc - (uint8_t *)&s_cfg);
        s_cfg.crc = cfg_crc16((const uint8_t *)&s_cfg, crc_len);

        cfg_write_page(&s_cfg);
        s_dirty = 0U;
    }
    /* 没改动就一个字不写 —— 延时落盘的"省"落在这里 */
}

void cfg_apply_thresholds(int16_t th_hi, int16_t th_lo,
                          uint16_t hum_hi, uint16_t li_lo)
{
    if ((s_cfg.temp_high_x10 != th_hi) || (s_cfg.temp_low_x10 != th_lo)
     || (s_cfg.humi_high_x10 != hum_hi) || (s_cfg.light_low_raw != li_lo))
    {
        s_cfg.temp_high_x10 = th_hi;
        s_cfg.temp_low_x10  = th_lo;
        s_cfg.humi_high_x10 = hum_hi;
        s_cfg.light_low_raw = li_lo;
        s_dirty = 1U;
        flash_cfg_flush();       /* apply 即落盘: 一次完整编辑=一次擦写,
                                    用户改 50 次中途值也不伤页(没 apply 就没写) */
    }
}
