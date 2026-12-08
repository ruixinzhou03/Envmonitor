/**
  ******************************************************************************
  * @file    lcd.h
  * @brief   TFTLCD(MCU屏, ILI9341/NT35510)驱动接口 —— FSMC 存储器映射访问
  ******************************************************************************
  * @note    手动新增文件(非 CubeMX 生成), 结构参考正点原子 HAL 例程
  *          (实验13 TFTLCD) 的 lcd.h, 按"配置进.ioc/驱动只管命令"分层改造:
  *          FSMC 和 GPIO 全部由 CubeMX 生成(.ioc), 本驱动只做两件事:
  *          ① 经 LCD_BASE 结构体指针读写 LCD 的命令/数据寄存器
  *          ② ILI9341 的初始化序列与绘图 API
  *
  * 硬件布局(原理图+例程双重印证, 见 README 第十五节):
  *   片选 NE4 → 基地址 0x6C00 0000; RS(命令/数据选择)接地址线 A10
  *   数据 16 位: PD14,PD15,PD0,PD1,PE7~PE15,PD8,PD9,PD10
  *   写 NWE=PD5  读 NOE=PD4  片选 NE4=PG12  RS=PG0  背光 LCD_BL=PB0(.ioc label)
  *
  * 8080 并口访问原理 —— "写地址就是发命令/发数据":
  *   LCD 的 RS 脚决定这次访问它当你是"发命令"还是"发数据"。
  *   RS 接在 A10 上 → CPU 访问"地址bit10=0"的位置时 RS=0(命令),
  *   访问"地址bit10=1"的位置时 RS=1(数据)。FSMC 自动产生 NE/NWE/NOE 时序。
  *   于是两句 C 赋值就完成一次总线交互 —— 这就是"把屏幕当外部存储器"。
  ******************************************************************************
  */
#ifndef __LCD_H__
#define __LCD_H__

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "main.h"

/* ---- FSMC 布局参数(与例程一致) ---- */
#define LCD_FSMC_NEX  4U   /* LCD 片选用 FSMC_NE4 → Bank1 子区4: 0x6C00 0000~0x6FFF FFFF */
#define LCD_FSMC_AX   10U  /* LCD 的 RS 脚接 FSMC_A10 → 访问地址 bit10 区分命令/数据 */

/* LCD 基地址推导(对照例程注释, 两种理解方式都给出):
   ① 直接算:  NE4 基地址 = 0x60000000 + 0x4000000*(4-1) = 0x6C00 0000
              A10 对应地址值 = 2^10 * 2(字节) = 0x800
              LCD_RAM 地址 = 0x6C00 0000 + 0x800 = 0x6C00 0800
              LCD_REG 地址 = LCD_RAM - 2 = 0x6C00 07FE (16位数据宽度, 步进2)
   ② 通用公式: LCD_BASE = (0x60000000 + 0x4000000*(x-1)) | ((1<<y)*2 - 2)
              x=片选号1~4, y=RS 所在地址线0~25 */
#define LCD_BASE  ((uint32_t)((0x60000000UL + (0x4000000UL * (LCD_FSMC_NEX - 1U))) \
                            | (((1UL << LCD_FSMC_AX) * 2UL) - 2UL)))

/* LCD "寄存器"结构体: REG 在前(地址bit10=0), RAM 在后(地址bit10=1), 恰好差2字节 */
typedef struct
{
  volatile uint16_t LCD_REG;   /* 写这里 = 发命令(RS=0) */
  volatile uint16_t LCD_RAM;   /* 写这里 = 发数据(RS=1); 读这里 = 收数据 */
} LCD_TypeDef;

#define LCD  ((LCD_TypeDef *)LCD_BASE)   /* 之后 LCD->LCD_REG / LCD->LCD_RAM 直接访问 */

/* ---- 背光控制(PB0, .ioc 里 label=LCD_BL, 初始高=上电即亮, 排除背光因素干扰调屏) ---- */
#define LCD_BL(x)  do{ HAL_GPIO_WritePin(LCD_BL_GPIO_Port, LCD_BL_Pin, \
                      (x) ? GPIO_PIN_SET : GPIO_PIN_RESET); }while(0)

/* ---- LCD 关键参数 ---- */
typedef struct
{
  uint16_t width;    /* 横向分辨率(受横竖屏影响) */
  uint16_t height;   /* 纵向分辨率 */
  uint16_t id;       /* 读到的控制器 ID(9341=ILI9341) */
  uint8_t  dir;      /* 0=竖屏 1=横屏 */
  uint16_t wramcmd;  /* 开始写 GRAM 的命令(0x2C) */
  uint16_t setxcmd;  /* 设置 x 范围的命令(0x2A) */
  uint16_t setycmd;  /* 设置 y 范围的命令(0x2B) */
} _lcd_dev;

extern _lcd_dev lcddev;          /* LCD 当前参数(初始化后全局可读, id 用来判断屏在不在) */
extern uint16_t g_point_color;   /* 画笔色(show_char 的有效点颜色, 缺省红) */
extern uint16_t g_back_color;    /* 背景色(字模"空点"画它 —— mode=0 的擦除就靠它) */

/* ---- 扫描方向定义(0x36 MADCTL 寄存器 bit5/6/7) ---- */
#define L2R_U2D  0U   /* 从左到右,从上到下(默认) */
#define DFT_SCAN_DIR  L2R_U2D

/* ---- 常用颜色(RGB565: 高5位R 中6位G 低5位B) ---- */
#define WHITE    0xFFFFU
#define BLACK    0x0000U
#define RED      0xF800U
#define GREEN    0x07E0U
#define BLUE     0x001FU
#define MAGENTA  0xF81FU   /* 红+蓝 */
#define YELLOW   0xFFE0U   /* 红+绿 */
#define CYAN     0x07FFU   /* 绿+蓝 */
#define BROWN    0xBC40U   /* 棕色(例程同款) */
#define BRRED    0xFC07U   /* 棕红色 */
#define GRAY     0x8430U   /* 灰色 */
#define LGRAY    0xC618U   /* 浅灰色, 适合做字体背景色 */

/* ---- 命令层的几个原语 ---- */
void lcd_wr_data(volatile uint16_t data);            /* 发数据(RS=1) */
void lcd_wr_regno(volatile uint16_t regno);          /* 发命令(RS=0) */
void lcd_write_reg(uint16_t regno, uint16_t data);   /* 发命令+数据 */

/* ---- 初始化与显示控制 ---- */
void lcd_init(void);   /* 背光先亮 → 读ID(9341/7789/5510探测链) → 按屏型初始化+清白屏; 未知屏:红屏盲诊断 */
void lcd_display_on(void);                           /* 开显示(0x29) */
void lcd_display_off(void);                          /* 关显示(0x28) */
void lcd_display_dir(uint8_t dir);                   /* 0=竖屏(240x320) 1=横屏(320x240) */

/* ---- 绘图 API ---- */
void lcd_set_window(uint16_t sx, uint16_t sy, uint16_t width, uint16_t height); /* 设窗口(加速连续写) */
void lcd_set_cursor(uint16_t x, uint16_t y);         /* 设光标(下一次写GRAM落点) */
void lcd_draw_point(uint16_t x, uint16_t y, uint32_t color);                     /* 画点(一切绘图的原子操作) */
uint32_t lcd_read_point(uint16_t x, uint16_t y);     /* 读点(9341: 两次读拼一个像素) */
void lcd_clear(uint16_t color);                      /* 全屏填充 */
void lcd_fill(uint16_t sx, uint16_t sy, uint16_t ex, uint16_t ey, uint32_t color);/* 矩形填充 */
void lcd_draw_hline(uint16_t x, uint16_t y, uint16_t len, uint16_t color);        /* 水平线 */
void lcd_draw_line(uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2, uint16_t color); /* 任意直线 */
void lcd_draw_rectangle(uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2, uint16_t color); /* 矩形框 */

/* ---- 文字显示(字库12/16点阵, 24/32未移植) ---- */
void lcd_show_char(uint16_t x, uint16_t y, char chr, uint8_t size, uint8_t mode, uint16_t color);
void lcd_show_string(uint16_t x, uint16_t y, uint16_t width, uint16_t height, uint8_t size, char *p, uint16_t color);
void lcd_show_num(uint16_t x, uint16_t y, uint32_t num, uint8_t len, uint8_t size, uint16_t color);

/* ---- 应用层辅助与演示(布局自适应分辨率, 9341/5510通用) ---- */
uint8_t lcd_ready(void);                    /* 屏已认出(9341/5510)=1; 应用层统一用它判断 */
void lcd_boot_demo(void);                   /* 开机演示: lcd_init+打印ID+三色带+标签+读回自检 */
void lcd_show_heartbeat(uint32_t count);    /* 心跳计数上屏(位置与boot_demo的标签匹配) */

#ifdef __cplusplus
}
#endif

#endif /* __LCD_H__ */
