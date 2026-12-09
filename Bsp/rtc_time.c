/**
  ******************************************************************************
  * @file    rtc_time.c
  * @brief   RTC 秒计数器读写 + 天数编码日历算法 + 上电自诊断
  ******************************************************************************
  * @note    日历算法原理(为什么不用 /24 %365 硬算):
  *          核心是把"日期"编码成一个整数: 从 2000-01-01 起的天数 days。
  *          闰年规则(4年一闰/100年不闰/400年又闰 → 2000~2099 内只需 4年一闰)
  *          藏在 days_from_civil 的月/年修正项里, 2月29日自然正确。
  *          秒 <-> 天数 <-> 年月日 三级换算, 每级都是 O(1) 纯整数运算。
  *          算法骨架来自经典 Howard Hinnant 的 days_from_civil 公开算法
  *          (C++ 标准库日期算法的出处), 按本项目裁剪到 2000~2099。
  *
  *          接口哲学: rtc_service() 定期把硬件计数器读进缓存 rtc_dt_t,
  *          消费者(menu)只读缓存不碰硬件 —— 中断和主循环各不越界。
  ******************************************************************************
  */
#include "rtc_time.h"
#include <string.h>

extern RTC_HandleTypeDef hrtc;     /* CubeMX 生成的 rtc.c 里的句柄 */

/* ---- 缓存: rtc_service() 定期刷新, rtc_get() 直接读 ---- */
static rtc_dt_t s_dt;
static uint8_t  s_valid = 0U;      /* 魔数在 = 1 */
static uint32_t s_last = 0U;       /* 上次刷新时刻; 0 = 挂起"强制刷新"请求 */

/* ==================== 日历核心算法(纯函数, 无硬件) ==================== */

/*
 * 年月日 → 从 2000-01-01 起的天数。
 * 月修正表: 前 11 个月累计天数(平年), 2 月的 29 天由闰日项单独处理 ——
 * 这就是"闰年不用 if 判断散落各处"的写法, 全部收进一个乘法一个除法。
 */
static uint32_t days_from_civil(uint16_t y, uint8_t m, uint8_t d)
{
    static const uint16_t cum[12] =           /* cum[m-1] = m 月之前累计天数 */
        { 0U, 31U, 59U, 90U, 120U, 151U, 181U, 212U, 243U, 273U, 304U, 334U };
    uint32_t days;
    uint32_t leap;

    y  = (uint16_t)(y - 2000U);               /* 年偏移 */
    leap = (uint32_t)((y + 3U) / 4U);          /* 2000 本身是闰年: 2000,2004,2008...
                                                   年偏移+3 再 /4 = 经过的闰日数
                                                   (2000~2099 区间 100/400 规则不触发) */
    days = (uint32_t)y * 365U + leap;
    days += cum[m - 1U];
    if ((m > 2U) && (((y % 4U) == 0U)))        /* 闰年的 2 月之后才吃闰日 */
    {
        days += 1U;
    }
    days += (uint32_t)(d - 1U);
    return days;
}

/* 天数 → 年月日(逐项还原, 每年最多 366 天的减法, 最多循环 100 次) */
static void civil_from_days(uint32_t days, uint16_t *y, uint8_t *m, uint8_t *d)
{
    static const uint8_t mdays[12] =
        { 31U, 28U, 31U, 30U, 31U, 30U, 31U, 31U, 30U, 31U, 30U, 31U };
    uint32_t y_off = 0U;
    uint32_t ydays;
    uint8_t  i;

    while (1)                                  /* 找年份: 一年一年往下减 */
    {
        ydays = 365U;
        if ((y_off % 4U) == 0U)
        {
            ydays = 366U;                      /* 2000,2004,... 闰年 */
        }
        if (days < ydays)
        {
            break;
        }
        days -= ydays;
        y_off++;
    }

    for (i = 0U; i < 12U; i++)                 /* 找月份: 一月一月往下减 */
    {
        uint8_t dim = mdays[i];
        if ((i == 1U) && ((y_off % 4U) == 0U))
        {
            dim = 29U;
        }
        if (days < dim)
        {
            break;
        }
        days -= dim;
    }

    *y = (uint16_t)(2000U + y_off);
    *m = (uint8_t)(i + 1U);
    *d = (uint8_t)(days + 1U);
}

/* ==================== 硬件读写原语 ==================== */

/* 日历 → 秒(rtc_set 与上电起跑共用) */
static uint32_t dt_to_sec(const rtc_dt_t *dt)
{
    return days_from_civil(dt->year, dt->month, dt->day) * 86400U
         + (uint32_t)dt->hour * 3600U
         + (uint32_t)dt->minute * 60U
         + (uint32_t)dt->second;
}

/* 写 32 位秒计数器(F1 写时序: 置 CNF 进配置态 → 写高低字 → 退 CNF 生效) */
static void rtc_write_cnt(uint32_t sec)
{
    RTC->CRL |= RTC_CRL_CNF;
    RTC->CNTH = (uint16_t)(sec >> 16);
    RTC->CNTL = (uint16_t)(sec & 0xFFFFU);
    RTC->CRL &= ~RTC_CRL_CNF;
    (void)HAL_RTC_WaitForSynchro(&hrtc);      /* 等 RTOFF 清零(写完成) */
}

/* ==================== 上电自诊断 ==================== */

/*
 * 读备份寄存器 BKP_DR1:
 *   0x5A5A = 之前设过时间(电池在或没断过电) → 计数器内容可信
 *   其他   = 备份域失忆(首次上电 / 没电池断过电) → 从编译时间起跑, 标"未设时"
 * F1 没有 HAL_BKPSRAM, 备份寄存器直接用 HAL 提供的 HAL_RTCEx_... 或直接
 * 读写 BKP->DR1(CMSIS 寄存器, 最直接)。这里用寄存器写法, 不依赖 HAL 版本。
 */
static uint8_t magic_ok(void)
{
    return (BKP->DR1 == RTC_MAGIC);
}

static void magic_write(void)
{
    /* 写备份寄存器前必须已 EnableBkUpAccess(MX_RTC_Init 的 MSP 里已做),
       且 PWR/BKP 时钟已开(同样在 MSP) —— 依赖 CubeMX 生成的顺序, 此处不再重复 */
    BKP->DR1 = RTC_MAGIC;
}

/*
 * 编译时间字符串 "__TIME__" 形如 "20:41:33", "__DATE__" 形如 "Dec  8 2026"
 * → 解析成 rtc_dt_t。作为"没电池时的起跑时间", 精度到分钟即可。
 * (编译时间烧进固件, 上电那一刻它就是"大概的现在", 走时从此刻起准。)
 */
static void dt_from_build(rtc_dt_t *dt)
{
    static const char months[12][4] =
        { "Jan", "Feb", "Mar", "Apr", "May", "Jun",
          "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
    const char *ds = __DATE__;                 /* "Mmm dd yyyy" */
    const char *ts = __TIME__;                 /* "hh:mm:ss"   */
    uint8_t i;

    memset(dt, 0, sizeof(*dt));

    dt->month = 1U;                            /* 兜底 */
    for (i = 0U; i < 12U; i++)
    {
        if (   (ds[0] == months[i][0])
            && (ds[1] == months[i][1])
            && (ds[2] == months[i][2]) )
        {
            dt->month = (uint8_t)(i + 1U);
            break;
        }
    }
    /* __DATE__ 的日期段: 单数字日是 "Mmm  D yyyy"(十位是空格!),
       双数字日才是 "Mmm DD yyyy" —— 按 '0' 硬算单数字日会得到负数(踩坑: 8 号) */
    dt->day = (ds[4] == ' ')
            ? (uint8_t)(ds[5] - '0')
            : (uint8_t)(((ds[4] - '0') * 10U) + (ds[5] - '0'));
    dt->year = (uint16_t)(((ds[7] - '0') * 1000U) + ((ds[8] - '0') * 100U)
                        + ((ds[9] - '0') * 10U)  +  (ds[10] - '0'));
    dt->hour   = (uint8_t)(((ts[0] - '0') * 10U) + (ts[1] - '0'));
    dt->minute = (uint8_t)(((ts[3] - '0') * 10U) + (ts[4] - '0'));
    dt->second = (uint8_t)(((ts[6] - '0') * 10U) + (ts[7] - '0'));
}

/* ==================== 对外接口 ==================== */

void rtc_service(void)
{
    uint32_t now = HAL_GetTick();
    uint32_t sec, days, rem;

    if ((s_last != 0U) && ((now - s_last) < 500U))   /* 500ms 自限; s_last==0
                                                        表示"强制刷新"请求 */
    {
        return;
    }
    s_last = now;

    /* ---- 上电一次性自诊断(必读 §7⑤ 两条路在这里自动分岔) ----
     * 魔数不在 = 备份域失忆(首次上电 / 没电池断过电):
     *   从编译时间起跑 —— 计数器有内容可显示, 但不写魔数,
     *   rtc_time_valid() 保持 0 → 主页提示 not set, 等用户去设置页校准。
     * 魔数在 = 电池/供电一直活着, 计数器内容可信, 什么都不做。 */
    {
        static uint8_t s_boot_done = 0U;
        if (s_boot_done == 0U)
        {
            rtc_dt_t dt;
            s_boot_done = 1U;
            if (magic_ok() == 0U)
            {
                dt_from_build(&dt);
                rtc_write_cnt(dt_to_sec(&dt));
            }
        }
    }

    /* 读 32 位秒计数器(F1 RTC 的本体)。
       32 位对齐读取, ARMv7-M 天然原子, 不需要关中断保护。 */
    sec = (uint32_t)(RTC->CNTH << 16) | (uint32_t)(RTC->CNTL);

    days = sec / 86400U;                      /* 天数与当天剩余秒 */
    rem  = sec % 86400U;

    s_dt.hour   = (uint8_t)(rem / 3600U);
    s_dt.minute = (uint8_t)((rem % 3600U) / 60U);
    s_dt.second = (uint8_t)(rem % 60U);

    /* 秒 → 年月日: 天数解释为"2000-01-01 起第 N 天"(set/起跑都是这个纪元) */
    civil_from_days(days, &s_dt.year, &s_dt.month, &s_dt.day);

    /* 星期: 2000-01-01 是周六(6)。days 对 7 取模平移。 */
    s_dt.weekday = (uint8_t)((days + 6U) % 7U);

    s_valid = magic_ok();
}

const rtc_dt_t *rtc_get(void)
{
    return (const rtc_dt_t *)&s_dt;
}

uint8_t rtc_time_valid(void)
{
    return s_valid;
}

void rtc_set(const rtc_dt_t *dt)
{
    /* 日期合法性裁剪(设置页的加减按键可能给出 2 月 30 日之类的值) */
    if (   (dt->year < 2000U) || (dt->year > 2099U)
        || (dt->month < 1U)   || (dt->month > 12U)
        || (dt->day < 1U)     || (dt->day > 31U)
        || (dt->hour > 23U)   || (dt->minute > 59U) || (dt->second > 59U))
    {
        return;
    }

    /* 日历 → 秒 → 计数器(公共原语) */
    rtc_write_cnt(dt_to_sec(dt));

    magic_write();                            /* 魔数 = "这个时间是人为设过的" */

    s_valid = 1U;
    s_last = 0U;   /* 下一拍强制刷缓存: 消除"500ms 内设置不生效"的边缘情况,
                      不依赖调用时机的假设(s_last 已挪到文件级静态) */
}
