/**
  ******************************************************************************
  * @file    menu.c
  * @brief   菜单框架: 函数指针页表驱动, 三张占位页(HOME/DATA/SET)
  ******************************************************************************
  * @note    三条纪律(架构文档 §6①):
  *          ① 页面只画不采 —— 数据等 sensor.c 写 env_data(M3+), 页面只读;
  *          ② 只刷变化 —— 静态框架 on_enter 画一次, on_tick 只碰动的区域;
  *          ③ 加一页 = 页表数组加一个 page_t, 框架代码零改动。
  *            (面试考点: 为什么函数指针表比 switch 嵌套好 —— 加页不碰旧代码,
  *             每页逻辑自治在一个函数组里, 不会"改一处全文件抖")
  *
  *          布局(480x800 竖屏, 16号字库宽8高16; 屏上文字只能 ASCII ——
  *          字库只有 ASCII 点阵, 中文显示要等进阶的 W25Q128 外挂字库):
  *            y 0~23   黑色标题栏(页名 + 页号 x/3)
  *            y 60~260 页面主体(占位内容, 标注哪个里程碑来填)
  *            y 760    状态行 "UP:秒表" —— on_tick 只刷这里(证明非阻塞活着)
  ******************************************************************************
  */
#include "menu.h"
#include "lcd.h"
#include "input.h"
#include "rtc_time.h"
#include "sensor.h"
#include "dht11.h"
#include "lsens.h"
#include "flash_cfg.h"  /* M6: 阈值配置(设置页编辑+退出兜底落盘) */
#include <string.h>
#include <stdio.h>      /* snprintf(DATA 页数字区用) */

/* ==================== 页面类型: 菜单框架的核心抽象 ==================== */
typedef struct
{
    const char *name;                  /* 页名(标题栏用, ASCII) */
    void (*on_enter)(void);            /* 进入: 整屏重画静态框架 */
    void (*on_tick)(void);             /* 周期: 只刷新变化区域 */
    void (*on_key)(key_val_t key);     /* 键值: 本页的交互规则 */
    void (*on_exit)(void);             /* 退出: 释放本页独占资源(占位页暂无) */
} page_t;

/* 页面下标(enum 当常量用, PAGE_NUM 顺带当数组长度) */
enum { PAGE_HOME = 0, PAGE_DATA, PAGE_SET, PAGE_NUM };

static const page_t s_pages[PAGE_NUM]; /* 页表(正式定义见文件末尾, 此处先声明给
                                           画图函数用 —— C 的先声明后使用) */
static uint8_t s_cur = PAGE_HOME;      /* 当前页下标 —— 切页就是改它 */

static void menu_goto(uint8_t idx);   /* 前向声明: 页面函数要用它 */

/* ==================== 公共绘图小工具 ==================== */

/* 时间字符串缓存: on_tick 比较"上次画的"和"这次要画的", 不变就不刷 ——
 * "只刷变化区域"纪律的落地: 秒变才动 8 个字符的宽度, 其余像素不碰 */
static char s_time_old[16] = "";

/* 主页 Time 行: "HH:MM:SS" + 未设时提示 */
static void home_time_tick(void)
{
    const rtc_dt_t *t = rtc_get();
    char buf[16];

    if (rtc_time_valid() != 0U)
    {
        buf[0] = '0' + (char)(t->hour / 10U);
        buf[1] = '0' + (char)(t->hour % 10U);
        buf[2] = ':';
        buf[3] = '0' + (char)(t->minute / 10U);
        buf[4] = '0' + (char)(t->minute % 10U);
        buf[5] = ':';
        buf[6] = '0' + (char)(t->second / 10U);
        buf[7] = '0' + (char)(t->second % 10U);
        buf[8] = '\0';
    }
    else
    {
        strcpy(buf, "not set");     /* 没魔数: 时间不可信, 提示用户去设置页 */
    }

    if (strcmp(buf, s_time_old) != 0)     /* 内容变了才动屏幕 */
    {
        strcpy(s_time_old, buf);
        /* 变化区域必须是"固定框"而非字符串宽度: 新串比旧串短时,
           字模自带的背景擦除只盖得住自己 —— 旧字符尾巴留在屏上(残影/重叠)。
           正确姿势: 先把整框擦白, 再画字。框宽 = 13字符×8px = 104px。 */
        lcd_fill(96U, 190U, 216U, 205U, WHITE);
        g_back_color = WHITE;
        lcd_show_string(96U, 190U, 120U, 16U, 16U, buf, BLACK);
    }
}

#define MENU_UP_LABEL_X  4U     /* 状态行 "UP:" 标签位置 */
#define MENU_UP_NUM_X    40U    /* 秒表数字位置(标签3字=24px, 留12px间隔) */
#define MENU_UP_Y        760U

/* 画标题栏: 黑底白字页名 + 右侧页号 x/3 */
static void draw_frame(uint8_t page_idx)
{
    char num[4];

    lcd_clear(WHITE);                                     /* 主体区白底 */
    lcd_fill(0U, 0U, (uint16_t)(lcddev.width - 1U), 23U, BLACK);

    g_back_color = BLACK;      /* 字模"空点"画背景色 —— 黑栏上画白字必须先改它,
                                  否则每个字会带一圈白色边框(mode=0 的擦除行为) */
    lcd_show_string(4U, 4U, lcddev.width, 16U, 16U,
                    (char *)s_pages[page_idx].name, WHITE);
    num[0] = (char)('1' + page_idx);
    num[1] = '/';
    num[2] = '3';
    num[3] = '\0';
    lcd_show_string((uint16_t)(lcddev.width - 40U), 4U, 40U, 16U, 16U, num, WHITE);
    g_back_color = WHITE;      /* 恢复: 主体文字才没有黑框 */
}

/* 状态行标签(静态, on_enter 画一次) */
static void status_draw_label(void)
{
    lcd_show_string(MENU_UP_LABEL_X, MENU_UP_Y, 80U, 16U, 16U, "UP:", BLACK);
}

/* 状态行走字(动态, 所有页共用 as on_tick)。
 * lcd_show_num 等宽5位、高位补空格, 空格用背景色"擦"旧数字 → 不残影 */
static void status_tick(void)
{
    lcd_show_num(MENU_UP_NUM_X, MENU_UP_Y, HAL_GetTick() / 1000U, 5U, 16U, BLACK);
}

/* ==================== ① 主页(环境数据总览, 占位) ==================== */
/* 日期行缓存(与时间行同款变化检测) */
static char s_date_old[16] = "";

/* 主页 Date 行: "YYYY-MM-DD WED"(weekday 0=周日) + 未设时占位 */
static void home_date_tick(void)
{
    static const char *const wd[7] =
        { "SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT" };
    const rtc_dt_t *t = rtc_get();
    char buf[16];

    if (rtc_time_valid() != 0U)
    {
        buf[0]  = (char)('0' + ((t->year / 1000U) % 10U));
        buf[1]  = (char)('0' + ((t->year / 100U) % 10U));
        buf[2]  = (char)('0' + ((t->year / 10U) % 10U));
        buf[3]  = (char)('0' + (t->year % 10U));
        buf[4]  = '-';
        buf[5]  = (char)('0' + (t->month / 10U));
        buf[6]  = (char)('0' + (t->month % 10U));
        buf[7]  = '-';
        buf[8]  = (char)('0' + (t->day / 10U));
        buf[9]  = (char)('0' + (t->day % 10U));
        buf[10] = ' ';
        buf[11] = wd[t->weekday % 7U][0];
        buf[12] = wd[t->weekday % 7U][1];
        buf[13] = wd[t->weekday % 7U][2];
        buf[14] = '\0';
    }
    else
    {
        strcpy(buf, "---- -- --");     /* 未设时占位, 与时间行 not set 呼应 */
    }

    if (strcmp(buf, s_date_old) != 0)
    {
        strcpy(s_date_old, buf);
        lcd_fill(96U, 210U, 216U, 225U, WHITE);      /* 固定框擦白(残影教训) */
        g_back_color = WHITE;
        lcd_show_string(96U, 210U, 120U, 16U, 16U, buf, BLACK);
    }
}

/* ---------- 主页温湿度行(读数据中枢, 变化检测 + 固定框擦除) ---------- */
static char s_th_old[2][12] = { "", "" };

/* 数值格式化(整数化×10 → "25.3"): v/10 整数部分 + '.' + v%10 一位小数 */
static void th_fmt(char *buf, int16_t v, const char *unit, uint8_t sim)
{
    uint16_t a = (uint16_t)((v < 0) ? -v : v);   /* DHT11 无负温, 防御性支持 */
    uint8_t  i = 0U;

    if (v < 0) { buf[i++] = '-'; }
    buf[i++] = (char)('0' + (a / 100U) % 10U);  /* 十位(温度<100, 十位可能为0) */
    buf[i++] = (char)('0' + (a / 10U) % 10U);
    buf[i++] = '.';
    buf[i++] = (char)('0' + a % 10U);
    buf[i++] = ' ';
    buf[i++] = unit[0];
    buf[i++] = unit[1];
    if (sim != 0U)
    {
        buf[i++] = ' ';
        buf[i++] = 'S';
        buf[i++] = 'I';
        buf[i++] = 'M';       /* 模拟数据必须挂标签(诚实纪律) */
    }
    buf[i] = '\0';
}

static void home_th_tick(void)
{
    const env_data_t *e = sensor_get();
    char buf[12];
    uint8_t row;

    for (row = 0U; row < 2U; row++)
    {
        if ((e->valid & ENV_VALID_TH) != 0U)
        {
            th_fmt(buf, (row == 0U) ? e->temp_x10 : (int16_t)e->humi_x10,
                   (row == 0U) ? "C " : "% ", dht11_is_sim());
        }
        else
        {
            strcpy(buf, "--");           /* 无数据: 明确显示 --, 不是 0 */
        }

        if (strcmp(buf, s_th_old[row]) != 0)
        {
            strcpy(s_th_old[row], buf);
            /* 固定框擦除(y=100 温度 / y=130 湿度, x96~216 与时间行同列) */
            lcd_fill(96U, (uint16_t)(100U + row * 30U),
                     216U, (uint16_t)(116U + row * 30U), WHITE);
            g_back_color = WHITE;
            lcd_show_string(96U, (uint16_t)(100U + row * 30U),
                            120U, 16U, 16U, buf, BLACK);
        }
    }
}

/* ---------- 主页光照行(双路: 模拟量+数字亮暗, 同一变化检测纪律) ---------- */
static char s_li_old[16] = "";

static void home_light_tick(void)
{
    const env_data_t *e = sensor_get();
    char buf[16];
    uint8_t i = 0U;
    uint16_t v;

    if ((e->valid & ENV_VALID_LIGHT) != 0U)
    {
        v = e->light_raw;
        buf[i++] = (char)('0' + (v / 1000U) % 10U);   /* 4 位等宽 0~4095 */
        buf[i++] = (char)('0' + (v / 100U) % 10U);
        buf[i++] = (char)('0' + (v / 10U) % 10U);
        buf[i++] = (char)('0' + v % 10U);
        buf[i++] = ' ';
        /* 数字路语义(2026-12-10 真板实测定案): 手电照=1, 不照=0 →
         * 亮=高电平, 暗=低电平。曾列 H/L 待实测判定 —— 实测前猜的两个
         * 方向都错(真实方向最直觉), 这就是"实测说了算"的现场教训 */
        if (e->light_dig != 0U)
        {
            buf[i++] = 'B';
            buf[i++] = 'R';
            buf[i++] = 'T';
        }
        else
        {
            buf[i++] = 'D';
            buf[i++] = 'A';
            buf[i++] = 'R';
            buf[i++] = 'K';
        }
        buf[i++] = ' ';
        if (lsens_adc_is_sim() != 0U)
        {
            buf[i++] = 'S';
            buf[i++] = 'I';
            buf[i++] = 'M';
        }
    }
    else
    {
        buf[i++] = '-';
        buf[i++] = '-';
    }
    buf[i] = '\0';

    if (strcmp(buf, s_li_old) != 0)
    {
        strcpy(s_li_old, buf);
        lcd_fill(96U, 160U, 216U, 176U, WHITE);   /* 固定框擦除 */
        g_back_color = WHITE;
        lcd_show_string(96U, 160U, 120U, 16U, 16U, buf, BLACK);
    }
}

/* 主页的 on_tick: 各"变化的区域"自己刷自己 */
static void home_tick(void)
{
    home_th_tick();
    home_light_tick();
    home_time_tick();
    home_date_tick();
    status_tick();
}

static void home_enter(void)
{
    s_time_old[0] = '\0';   /* 重置变化检测缓存: 强制下一拍重画所有动态行 */
    s_date_old[0] = '\0';
    s_th_old[0][0] = '\0';
    s_th_old[1][0] = '\0';
    s_li_old[0] = '\0';
    draw_frame(PAGE_HOME);
    lcd_show_string(16U, 60U,  lcddev.width, 16U, 16U, "EnvMonitor  M4+M5", BLACK);
    lcd_show_string(16U, 100U, 80U, 16U, 16U, "Temp :", BLACK);
    lcd_show_string(16U, 130U, 80U, 16U, 16U, "Humi :", BLACK);
    lcd_show_string(16U, 160U, 80U, 16U, 16U, "Light:", BLACK);
    lcd_show_string(96U, 160U, 120U, 16U, 16U, "--", BLACK);
    lcd_show_string(16U, 190U, 80U, 16U, 16U, "Time :", BLACK);
    lcd_show_string(96U, 190U, 120U, 16U, 16U, "waiting RTC...", BLACK);
    lcd_show_string(16U, 210U, 80U, 16U, 16U, "Date :", BLACK);
    lcd_show_string(96U, 210U, 120U, 16U, 16U, "---- -- --", BLACK);
    lcd_show_string(16U, 240U, lcddev.width, 16U, 16U, "short: OK / next / prev", BLACK);
    lcd_show_string(16U, 260U, lcddev.width, 16U, 16U, "hold any key = BACK", BLACK);
    status_draw_label();
    status_tick();
}

static void home_key(key_val_t key)
{
    if (key == KEY_VAL_DOWN)
    {
        menu_goto(PAGE_DATA);
    }
    else if (key == KEY_VAL_UP)      /* 环形: 首页往上绕到尾页 */
    {
        menu_goto(PAGE_SET);
    }
    /* OK/BACK 在主页无动作(已是根页) */
}

/* ==================== ② 数据页(全量数据快照) ==================== */
/* 显示 env_data 全量 + 采集新鲜度(数字行), 与主页区别:
 * 主页=常用摘要, 数据页=完整快照(含原始量与有效位) */

/* 变化检测缓存: 定义必须在使用它的 data_enter 之前(C 编译器从上往下读,
   用在定义前 = "identifier undefined" —— 2026-12-10 编译踩坑) */
static char s_data_old[5][24] = { "", "", "", "", "" };

static void data_enter(void)
{
    memset(s_data_old, 0, sizeof(s_data_old));   /* 强制下一拍全量重画 */
    draw_frame(PAGE_DATA);
    lcd_show_string(16U, 60U, lcddev.width, 16U, 16U, "Full data snapshot", BLACK);
    lcd_show_string(16U, 90U,  64U, 16U, 16U, "raw T :", BLACK);
    lcd_show_string(16U, 110U, 64U, 16U, 16U, "raw H :", BLACK);
    lcd_show_string(16U, 130U, 64U, 16U, 16U, "light :", BLACK);
    lcd_show_string(16U, 150U, 64U, 16U, 16U, "PF8   :", BLACK);
    lcd_show_string(16U, 170U, 64U, 16U, 16U, "valid :", BLACK);
    status_draw_label();
    status_tick();
}

/* 数据页 tick: 变化检测 + 固定框擦除(数字宽度变化不残影), 只刷动态数字区 */
static void data_row(uint8_t row, uint16_t y, uint16_t w, const char *txt)
{
    if (strcmp(txt, s_data_old[row]) != 0)
    {
        strcpy(s_data_old[row], txt);
        lcd_fill(96U, y, (uint16_t)(96U + w), (uint16_t)(y + 16U), WHITE);
        g_back_color = WHITE;
        lcd_show_string(96U, y, w, 16U, 16U, (char *)txt, BLACK);
    }
}

static void data_tick(void)
{
    const env_data_t *e = sensor_get();
    const rtc_dt_t   *t = rtc_get();
    char buf[24];

    (void)snprintf(buf, sizeof(buf), "%5d", (int)e->temp_x10);
    data_row(0U, 90U, 80U, buf);

    (void)snprintf(buf, sizeof(buf), "%5u", (unsigned)e->humi_x10);
    data_row(1U, 110U, 80U, buf);

    (void)snprintf(buf, sizeof(buf), "%5u", (unsigned)e->light_raw);
    data_row(2U, 130U, 80U, buf);

    (void)snprintf(buf, sizeof(buf), "%5u", (unsigned)e->light_dig);
    data_row(3U, 150U, 80U, buf);

    (void)snprintf(buf, sizeof(buf), "0x%02X %02u:%02u",
                   (unsigned)e->valid, (unsigned)t->hour, (unsigned)t->minute);
    data_row(4U, 170U, 160U, buf);

    status_tick();
}

static void data_key(key_val_t key)
{
    if (key == KEY_VAL_DOWN)
    {
        menu_goto(PAGE_SET);
    }
    else if ((key == KEY_VAL_UP) || (key == KEY_VAL_BACK) || (key == KEY_VAL_TURBO))
    {                                  /* TURBO 在非编辑页语义=返回(行为不退化) */
        menu_goto(PAGE_HOME);
    }
}

/* ==================== ③ 设置页(M3: 时间设置; M6 将加阈值项) ==================== */

/* 设置页状态: 9 字段 = 时间5(年/月/日/时/分) + 阈值4(温高/温低/湿高/光低) */
#define SET_FIELD_NUM  9U
static uint8_t  s_set_field = 0U;               /* 0=年..4=分 5=温高..8=光低 */
static uint16_t s_val[SET_FIELD_NUM];           /* 暂存值(进编辑时载入) */
static uint16_t s_orig[SET_FIELD_NUM];          /* 进编辑时的快照(应用时判改了哪组) */
static uint8_t  s_editing = 0U;                 /* 1=正在编辑, 0=浏览态 */
static uint8_t  s_turbo  = 0U;                  /* M6补课: 加速档 0=±1 1=±10 */

/* 字段范围表: UP/DOWN 在 [min,max] 内环形加减, 到头回卷 */
static const uint16_t s_fmin[SET_FIELD_NUM] =
    { 2000U, 1U, 1U, 0U, 0U, 100U, 0U, 200U, 0U };
static const uint16_t s_fmax[SET_FIELD_NUM] =
    { 2099U, 12U, 31U, 23U, 59U, 500U, 400U, 1000U, 4095U };

/* 某年某月的真实天数(应用时把"2月30日"这类组合收敛到当月最后一天) */
static uint8_t set_max_day(uint16_t y, uint8_t m)
{
    static const uint8_t md[12] =
        { 31U, 28U, 31U, 30U, 31U, 30U, 31U, 31U, 30U, 31U, 30U, 31U };
    uint8_t d = md[m - 1U];
    if ((m == 2U) && ((y % 4U) == 0U))
    {
        d = 29U;                          /* 2000~2099 区间: 4年一闰即可 */
    }
    return d;
}

/* 反视频盒子: 先填底色块, 再让字模"空点"画同色背景(黑底白字高亮);
 * 只把字画白不填黑底 = 白底白字隐形(2026-12-08 踩坑)。
 * M6.2: 盒子下方带小标签 cap —— 没标签的设置界面只有设计者看得懂
 * (用户实测反馈: 只有数字分辨不了), 可读性优先于省像素 */
static void set_draw_box(uint16_t x, uint16_t y, uint16_t w,
                         const char *txt, uint8_t active, const char *cap)
{
    if (active != 0U)
    {
        lcd_fill(x, y, (uint16_t)(x + w), (uint16_t)(y + 20U), BLACK);
        g_back_color = BLACK;             /* 字模空点画黑 → 黑底浑然一体 */
        lcd_show_string((uint16_t)(x + 10U), (uint16_t)(y + 2U),
                        (uint16_t)(w - 10U), 16U, 16U, (char *)txt, WHITE);
    }
    else
    {
        lcd_fill(x, y, (uint16_t)(x + w), (uint16_t)(y + 20U), WHITE);
        g_back_color = WHITE;
        lcd_show_string((uint16_t)(x + 10U), (uint16_t)(y + 2U),
                        (uint16_t)(w - 10U), 16U, 16U, (char *)txt, BLACK);
    }

    if (cap != NULL)                      /* 盒下小标签(12号字): 语义自解释 */
    {
        g_back_color = WHITE;
        lcd_show_string(x, (uint16_t)(y + 22U), w, 12U, 12U, (char *)cap, BLACK);
    }
}

/* 阈值盒子的字符串: ×10 整数 → "28.0" / "80.0"; 光低是 4 位原始值 "0800" */
static void set_fmt_x10(char *buf, uint16_t v10)
{
    buf[0] = (char)('0' + (char)((v10 / 1000U) % 10U));   /* 百位(>99.9 时) */
    buf[1] = (char)('0' + (char)((v10 / 100U) % 10U));    /* 十位           */
    buf[2] = '.';
    buf[3] = (char)('0' + (char)((v10 / 10U) % 10U));     /* 个位           */
    buf[4] = (char)('0' + (char)(v10 % 10U));             /* 一位小数       */
    buf[5] = '\0';
}

static void set_draw_fields(void)
{
    const rtc_dt_t *t = rtc_get();
    const cfg_t    *c = cfg_get();
    uint16_t v[SET_FIELD_NUM];
    char buf[8];
    uint8_t f;

    /* 浏览态显示真实时间+当前配置; 编辑态显示暂存值 */
    if (s_editing != 0U)
    {
        for (f = 0U; f < SET_FIELD_NUM; f++)
        {
            v[f] = s_val[f];
        }
    }
    else
    {
        v[0] = t->year;
        v[1] = t->month;
        v[2] = t->day;
        v[3] = t->hour;
        v[4] = t->minute;
        v[5] = (uint16_t)c->temp_high_x10;
        v[6] = (uint16_t)c->temp_low_x10;
        v[7] = c->humi_high_x10;
        v[8] = c->light_low_raw;
    }

    /* 行标签 */
    lcd_show_string(16U, 96U,  64U, 16U, 16U, "DATE", BLACK);
    lcd_show_string(16U, 140U, 64U, 16U, 16U, "TIME", BLACK);
    lcd_show_string(16U, 184U, 64U, 16U, 16U, "TEMP", BLACK);
    lcd_show_string(16U, 228U, 64U, 16U, 16U, "HUMI", BLACK);
    lcd_show_string(16U, 272U, 64U, 16U, 16U, "LIGHT", BLACK);

    /* DATE 行(y=96): [2026] - [12] - [10] */
    buf[0] = (char)('0' + ((v[0] / 1000U) % 10U));
    buf[1] = (char)('0' + ((v[0] / 100U) % 10U));
    buf[2] = (char)('0' + ((v[0] / 10U) % 10U));
    buf[3] = (char)('0' + (v[0] % 10U));
    buf[4] = '\0';
    set_draw_box(96U, 94U, 52U, buf,
                 (uint8_t)((s_editing != 0U) && (s_set_field == 0U)), NULL);

    buf[0] = (char)('0' + (char)(v[1] / 10U));
    buf[1] = (char)('0' + (char)(v[1] % 10U));
    buf[2] = '\0';
    set_draw_box(164U, 94U, 36U, buf,
                 (uint8_t)((s_editing != 0U) && (s_set_field == 1U)), NULL);

    buf[0] = (char)('0' + (char)(v[2] / 10U));
    buf[1] = (char)('0' + (char)(v[2] % 10U));
    buf[2] = '\0';
    set_draw_box(216U, 94U, 36U, buf,
                 (uint8_t)((s_editing != 0U) && (s_set_field == 2U)), NULL);

    /* TIME 行(y=140): [HH] : [MM] */
    buf[0] = (char)('0' + (char)(v[3] / 10U));
    buf[1] = (char)('0' + (char)(v[3] % 10U));
    buf[2] = '\0';
    set_draw_box(96U, 138U, 36U, buf,
                 (uint8_t)((s_editing != 0U) && (s_set_field == 3U)), NULL);

    buf[0] = (char)('0' + (char)(v[4] / 10U));
    buf[1] = (char)('0' + (char)(v[4] % 10U));
    buf[2] = '\0';
    set_draw_box(164U, 138U, 36U, buf,
                 (uint8_t)((s_editing != 0U) && (s_set_field == 4U)), NULL);

    /* TEMP 行(y=184): 高/低阈值(报警上下界) */
    set_fmt_x10(buf, v[5]);
    set_draw_box(96U, 182U, 52U, buf,
                 (uint8_t)((s_editing != 0U) && (s_set_field == 5U)), "MAX C");
    set_fmt_x10(buf, v[6]);
    set_draw_box(164U, 182U, 52U, buf,
                 (uint8_t)((s_editing != 0U) && (s_set_field == 6U)), "MIN C");

    /* HUMI 行(y=228): 湿度上限(过潮报警) */
    set_fmt_x10(buf, v[7]);
    set_draw_box(96U, 226U, 52U, buf,
                 (uint8_t)((s_editing != 0U) && (s_set_field == 7U)), "MAX %");

    /* LIGHT 行(y=272): 光照下限(过暗报警, ADC 原始值 0~4095) */
    buf[0] = (char)('0' + (char)((v[8] / 1000U) % 10U));
    buf[1] = (char)('0' + (char)((v[8] / 100U) % 10U));
    buf[2] = (char)('0' + (char)((v[8] / 10U) % 10U));
    buf[3] = (char)('0' + (char)(v[8] % 10U));
    buf[4] = '\0';
    set_draw_box(96U, 270U, 52U, buf,
                 (uint8_t)((s_editing != 0U) && (s_set_field == 8U)), "MIN lx");

    g_back_color = WHITE;                 /* 恢复主体区默认背景 */
}

static void set_enter(void)
{
    draw_frame(PAGE_SET);
    lcd_show_string(16U, 60U, lcddev.width, 16U, 16U, "Time & Alarm thresholds", BLACK);
    s_turbo = 0U;                     /* 进页重置加速档(状态不跨页携带) */

    /* 分隔符(静态画一次, 位置在盒子间隙, 盒子重画不会碰到它们) */
    lcd_show_string(152U, 96U, 8U, 16U, 16U, "-", BLACK);
    lcd_show_string(204U, 96U, 8U, 16U, 16U, "-", BLACK);
    lcd_show_string(136U, 140U, 8U, 16U, 16U, ":", BLACK);

    s_editing = 0U;                    /* 进页先浏览态, 显示当前时间+配置 */
    set_draw_fields();

    lcd_show_string(16U, 320U, lcddev.width, 16U, 16U, "OK: edit 9 fields -> apply", BLACK);
    lcd_show_string(16U, 340U, lcddev.width, 16U, 16U, "edit: hold KEY= turbo x10", BLACK);
    status_draw_label();
    status_tick();
}

/* 编辑态加速档标签(右上角小字): TURBO 开时显示, 关时擦掉 —— 固定框纪律 */
static void set_draw_turbo(void)
{
    if (s_turbo != 0U)
    {
        g_back_color = WHITE;
        lcd_show_string((uint16_t)(lcddev.width - 72U), 60U, 72U, 16U, 16U,
                       "TURBO", RED);
    }
    else
    {
        lcd_fill((uint16_t)(lcddev.width - 72U), 60U,
                 (uint16_t)(lcddev.width - 4U), 76U, WHITE);
    }
}

/* SET 页退出钩子(页表 on_exit —— M1 留的口子第一次派上用场):
 * 离开设置页时兜底落盘一次(apply 时已写过则 dirty=0, 此处无事发生) */
static void set_exit_hook(void)
{
    flash_cfg_flush();
}

static void set_key(key_val_t key)
{
    if (key == KEY_VAL_BACK)          /* WKUP: 任何状态都返回(逃生口惯例) */
    {
        s_editing = 0U;
        s_turbo  = 0U;
        menu_goto(PAGE_HOME);
        return;
    }

    if (key == KEY_VAL_TURBO)         /* KEY0~2 长按: 语义随状态走 */
    {
        if (s_editing != 0U)
        {
            s_turbo = (uint8_t)(s_turbo ^ 1U);   /* 编辑态: 切加速档 ±1/±10 */
            set_draw_turbo();
        }
        else
        {
            menu_goto(PAGE_HOME);      /* 浏览态: 当返回用(与原行为一致) */
        }
        return;
    }

    if (s_editing == 0U)              /* ---- 浏览态: OK=进入编辑 ---- */
    {
        if (key == KEY_VAL_OK)
        {
            const rtc_dt_t *t = rtc_get();
            const cfg_t    *c = cfg_get();
            uint8_t f;

            s_editing   = 1U;
            s_set_field = 0U;                 /* 从"年"开始 */
            s_val[0] = t->year;               /* 暂存初值 = 当前时间+当前配置 */
            s_val[1] = t->month;
            s_val[2] = t->day;
            s_val[3] = t->hour;
            s_val[4] = t->minute;
            s_val[5] = (uint16_t)c->temp_high_x10;
            s_val[6] = (uint16_t)c->temp_low_x10;
            s_val[7] = c->humi_high_x10;
            s_val[8] = c->light_low_raw;
            for (f = 0U; f < SET_FIELD_NUM; f++)
            {
                s_orig[f] = s_val[f];         /* 快照: 应用时判"哪组真的改了" */
            }
            set_draw_fields();
        }
        else if (key == KEY_VAL_DOWN)
        {
            menu_goto(PAGE_HOME);
        }
        else if (key == KEY_VAL_UP)
        {
            menu_goto(PAGE_DATA);
        }
    }
    else                              /* ---- 编辑态: UP/DOWN 加减, OK 切字段/应用 ---- */
    {
        if ((key == KEY_VAL_UP) || (key == KEY_VAL_DOWN))
        {
            uint16_t v  = s_val[s_set_field];
            uint16_t lo = s_fmin[s_set_field];
            uint16_t hi = s_fmax[s_set_field];
            uint16_t step = (s_turbo != 0U) ? 10U : 1U;   /* M6补课: 加速档 */

            if (key == KEY_VAL_UP)
            {                       /* 环形 +step: 到顶回卷(大步进时先绕一圈) */
                if (v > (uint16_t)(hi - step))
                {
                    v = lo;         /* 快到顶(不足一步) → 回卷到底 */
                }
                else
                {
                    v = (uint16_t)(v + step);
                }
            }
            else
            {
                if (v < (uint16_t)(lo + step))
                {
                    v = hi;         /* 不足一步 → 回卷到顶 */
                }
                else
                {
                    v = (uint16_t)(v - step);
                }
            }
            s_val[s_set_field] = v;
        }
        else if (key == KEY_VAL_OK)
        {
            if (s_set_field < (uint8_t)(SET_FIELD_NUM - 1U))
            {
                s_set_field++;       /* 下一个: 年→月→日→时→分→温高→温低→湿高→光低 */
            }
            else
            {
                /* ---- 光低调完 = 应用。按快照分组落硬件: ----
                 * 时间组(0~4)变了才 rtc_set —— 只改阈值时不重置走时的秒;
                 * 阈值组(5~8)交给 cfg_apply_thresholds(内部值没变不写页) */
                uint8_t i;
                uint8_t time_changed = 0U;

                for (i = 0U; i <= 4U; i++)
                {
                    if (s_val[i] != s_orig[i])
                    {
                        time_changed = 1U;
                        break;
                    }
                }
                if (time_changed != 0U)
                {
                    rtc_dt_t dt;
                    const rtc_dt_t *t = rtc_get();
                    uint8_t mday = set_max_day(s_val[0], (uint8_t)s_val[1]);

                    dt = *t;
                    dt.year   = s_val[0];
                    dt.month  = (uint8_t)s_val[1];
                    dt.day    = (s_val[2] > mday) ? mday : (uint8_t)s_val[2];
                    dt.hour   = (uint8_t)s_val[3];
                    dt.minute = (uint8_t)s_val[4];
                    dt.second = 0U;
                    rtc_set(&dt);
                    rtc_service();
                }

                cfg_apply_thresholds((int16_t)s_val[5], (int16_t)s_val[6],
                                     s_val[7], s_val[8]);
                s_editing = 0U;      /* 回浏览态 */
            }
        }
        set_draw_fields();            /* 编辑态每次按键都重画字段区 */
    }
}

/* ==================== 页表: 加一页 = 这里加一行, 框架零改动 ==================== */
static const page_t s_pages[PAGE_NUM] =
{
    /* name       on_enter     on_tick      on_key     on_exit        */
    { "HOME",     home_enter,  home_tick,   home_key,  NULL },
    { "DATA",     data_enter,  data_tick,   data_key,  NULL },
    { "SET",      set_enter,   status_tick, set_key,   set_exit_hook },  /* on_exit: 兜底落盘 */
};

/* ==================== 框架核心 ==================== */

/*
 * 切页: exit(旧页) → 改下标 → enter(新页)。
 * 占位页 on_exit 全空, 但框架把"退出钩子"留着 —— 以后某页要停采样/关外设,
 * 就是在这里还, 不用动框架。
 */
static void menu_goto(uint8_t idx)
{
    if (idx >= (uint8_t)PAGE_NUM)
    {
        return;                     /* 防御: 下标只会来自 enum, 但框架不假设 */
    }
    if (s_pages[s_cur].on_exit != NULL)
    {
        s_pages[s_cur].on_exit();
    }
    s_cur = idx;
    s_pages[s_cur].on_enter();
}

void menu_init(void)
{
    s_cur = PAGE_HOME;
    s_pages[s_cur].on_enter();
}

void menu_process(void)
{
    static uint32_t s_last = 0U;
    uint32_t now = HAL_GetTick();
    key_val_t k;

    /* 1) 键值: 实时响应(一拍内可能攒了多个事件, 全部处理掉) */
    while ((k = input_get_key()) != KEY_VAL_NONE)
    {
        s_pages[s_cur].on_key(k);
    }

    /* 2) 刷新: 100ms 一拍, 只刷变化区域(当前 = 状态行秒表) */
    if ((now - s_last) >= 100U)
    {
        s_last = now;
        s_pages[s_cur].on_tick();
    }
}
