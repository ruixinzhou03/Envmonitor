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
static void home_enter(void)
{
    draw_frame(PAGE_HOME);
    lcd_show_string(16U, 60U,  lcddev.width, 16U, 16U, "EnvMonitor  M1 skeleton", BLACK);
    lcd_show_string(16U, 100U, lcddev.width, 16U, 16U, "Temp : --   (fill M4)", BLACK);
    lcd_show_string(16U, 130U, lcddev.width, 16U, 16U, "Humi : --   (fill M4)", BLACK);
    lcd_show_string(16U, 160U, lcddev.width, 16U, 16U, "Light: --   (fill M5)", BLACK);
    lcd_show_string(16U, 190U, lcddev.width, 16U, 16U, "Time : --   (fill M3)", BLACK);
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

/* ==================== ② 数据页(历史/曲线, 占位) ==================== */
static void data_enter(void)
{
    draw_frame(PAGE_DATA);
    lcd_show_string(16U, 60U,  lcddev.width, 16U, 16U, "Data page (placeholder)", BLACK);
    lcd_show_string(16U, 100U, lcddev.width, 16U, 16U, "light curve : M5+", BLACK);
    lcd_show_string(16U, 130U, lcddev.width, 16U, 16U, "history log  : SD (adv.10)", BLACK);
    lcd_show_string(16U, 160U, lcddev.width, 16U, 16U, "OK unused on this page", BLACK);
    status_draw_label();
    status_tick();
}

static void data_key(key_val_t key)
{
    if (key == KEY_VAL_DOWN)
    {
        menu_goto(PAGE_SET);
    }
    else if ((key == KEY_VAL_UP) || (key == KEY_VAL_BACK))
    {
        menu_goto(PAGE_HOME);
    }
}

/* ==================== ③ 设置页(报警阈值, 占位) ==================== */
static void set_enter(void)
{
    draw_frame(PAGE_SET);
    lcd_show_string(16U, 60U,  lcddev.width, 16U, 16U, "Settings (placeholder)", BLACK);
    lcd_show_string(16U, 100U, lcddev.width, 16U, 16U, "Temp high : 28.0 C  (M6)", BLACK);
    lcd_show_string(16U, 130U, lcddev.width, 16U, 16U, "Humi high : 80 %    (M6)", BLACK);
    lcd_show_string(16U, 160U, lcddev.width, 16U, 16U, "Light low : 1000    (M6)", BLACK);
    lcd_show_string(16U, 190U, lcddev.width, 16U, 16U, "OK = edit values (M6)", BLACK);
    status_draw_label();
    status_tick();
}

static void set_key(key_val_t key)
{
    if (key == KEY_VAL_DOWN)        /* 环形: 尾页往下绕回首页 */
    {
        menu_goto(PAGE_HOME);
    }
    else if (key == KEY_VAL_UP)
    {
        menu_goto(PAGE_DATA);
    }
    else if (key == KEY_VAL_BACK)
    {
        menu_goto(PAGE_HOME);
    }
}

/* ==================== 页表: 加一页 = 这里加一行, 框架零改动 ==================== */
static const page_t s_pages[PAGE_NUM] =
{
    /* name       on_enter     on_tick      on_key     on_exit */
    { "HOME",     home_enter,  status_tick, home_key,  NULL },
    { "DATA",     data_enter,  status_tick, data_key,  NULL },
    { "SET",      set_enter,   status_tick, set_key,   NULL },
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
