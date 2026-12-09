/**
  ******************************************************************************
  * @file    lcd.c
  * @brief   TFTLCD(MCU屏, ILI9341/NT35510)驱动 —— 只管命令, 不管总线
  ******************************************************************************
  * @note    手动新增文件(非 CubeMX 生成), 移植自正点原子 HAL 例程(实验13),
  *          按本工程分层规矩改造:
  *   ① 例程的 lcd_init 里手写 FSMC+GPIO 初始化 → 全部划归 .ioc/CubeMX,
  *      本文件只剩"经 LCD_BASE 指针访问命令/数据寄存器"+ILI9341 初始化序列;
  *   ② 例程的 lcd_init 里 printf ID → 删掉(驱动沉默, main.c 负责打印);
  *   ③ 例程支持 7 种控制器 → 本版支持两种: ILI9341(2.8寸, ID=0x9341,
  *      命令8位) 和 NT35510(4.3寸官方屏, ID=0x5510, 480x800, 命令16位,
  *      读ID要先发0xF000解锁再读0xC500/C501 —— 本板实测为后者,
  *      2026-12-01 例程HEX实证)。两者都不认识时执行"盲初始化诊断"(见lcd_init):
  *      写路径与读路径独立 —— 盲跑9341序列+把屏刷成红色,
  *      屏变红=写路径通(读路径或屏型另有问题), 屏白/黑=模块不在总线上。
  *      NT35510 三个关键差异: 命令是16位(如写GRAM=0x2C00); 每个参数前都要
  *      先写一次"参数地址"(0x2A00/0x2A01/...); 分辨率480x800。
  *   ④ delay_ms → HAL_Delay; 字库只带 12/16 点阵(24/32 需要 flash, 暂缓)
  ******************************************************************************
  */
#include "lcd.h"
#include "lcdfont.h"   /* ASCII字库(被本文件独占包含) */
#include <stdio.h>     /* 仅应用层演示函数(lcd_boot_demo)用printf */

/* 画笔/背景色: show_char 的 mode=0 用背景色"擦"无效位 */
uint16_t g_point_color = RED;    /* 画笔色 */
uint16_t g_back_color  = WHITE;  /* 背景色 */

/* LCD 当前参数(id 在 lcd_init 后有效) */
_lcd_dev lcddev;

/**
  * @brief  发数据(RS=1, 写 LCD_RAM)
  */
void lcd_wr_data(volatile uint16_t data)
{
  data = data;            /* 防止被-O2优化掉这次访问(volatile语义双保险) */
  LCD->LCD_RAM = data;
}

/**
  * @brief  发命令(RS=0, 写 LCD_REG)
  */
void lcd_wr_regno(volatile uint16_t regno)
{
  regno = regno;
  LCD->LCD_REG = regno;
}

/**
  * @brief  发命令+数据
  */
void lcd_write_reg(uint16_t regno, uint16_t data)
{
  LCD->LCD_REG = regno;
  LCD->LCD_RAM = data;
}

/**
  * @brief  内部小延时: 两条读命令之间给 LCD 一点喘息(手册的读间隔要求)
  */
static void lcd_opt_delay(uint32_t i)
{
  volatile uint32_t n = i;   /* volatile: 本工程-O3优化, 不加这个整个函数会被删掉 */
  while (n--) { }
}

/**
  * @brief  读数据(RS=1, 读 LCD_RAM)
  * @note   每次读 FSMC 都产生一次 NOE 时序, LCD 被动把数据驱到总线上
  */
static uint16_t lcd_rd_data(void)
{
  volatile uint16_t ram;
  lcd_opt_delay(2);
  ram = LCD->LCD_RAM;
  return ram;
}

/**
  * @brief  准备写 GRAM(发"开始写显存"命令, 之后连发的数据依次落进显存)
  */
static void lcd_write_ram_prepare(void)
{
  LCD->LCD_REG = lcddev.wramcmd;
}

/**
  * @brief  开显示
  * @note   9341: 0x29; 5510: 0x2900(16位命令)
  */
void lcd_display_on(void)
{
  if (lcddev.id == 0x5510)
  {
    lcd_wr_regno(0x2900);
  }
  else
  {
    lcd_wr_regno(0x29);
  }
}

/**
  * @brief  关显示
  */
void lcd_display_off(void)
{
  if (lcddev.id == 0x5510)
  {
    lcd_wr_regno(0x2800);
  }
  else
  {
    lcd_wr_regno(0x28);
  }
}

/**
  * @brief  设置光标(下一次写 GRAM 的落点)
  * @note   9341 族: 发 0x2A/0x2B + 16位坐标(高字节在前), 只设起点
  */
void lcd_set_cursor(uint16_t x, uint16_t y)
{
  if (lcddev.id == 0x5510)
  {
    /* NT35510: 每个参数前都要先写一次"参数地址"(命令+0/+1 交替) */
    lcd_wr_regno(lcddev.setxcmd);
    lcd_wr_data(x >> 8);
    lcd_wr_regno(lcddev.setxcmd + 1);
    lcd_wr_data(x & 0xFF);
    lcd_wr_regno(lcddev.setycmd);
    lcd_wr_data(y >> 8);
    lcd_wr_regno(lcddev.setycmd + 1);
    lcd_wr_data(y & 0xFF);
  }
  else    /* 9341: 一次命令, 连发参数 */
  {
    lcd_wr_regno(lcddev.setxcmd);
    lcd_wr_data(x >> 8);
    lcd_wr_data(x & 0xFF);
    lcd_wr_regno(lcddev.setycmd);
    lcd_wr_data(y >> 8);
    lcd_wr_data(y & 0xFF);
  }
}

/**
  * @brief  设置扫描方向(0x36 MADCTL) —— 只保留 9341 相关分支
  * @note   bit7/6/5 控制行列扫描方向; bit3(BGR) 告诉 9341 我们按 RGB 送数。
  *         若显示出来红蓝互换, 就是这里(或例程值)的差别。
  */
static void lcd_scan_dir(uint8_t dir)
{
  uint16_t regval = 0;
  uint16_t temp;

  /* 横屏时例程把 0~7 号方向换算成竖屏体系再算寄存器值(保证人眼方向一致) */
  if (lcddev.dir == 1)
  {
    switch (dir)
    {
      case 0: dir = 6; break;
      case 1: dir = 7; break;
      case 2: dir = 4; break;
      case 3: dir = 5; break;
      case 4: dir = 1; break;
      case 5: dir = 0; break;
      case 6: dir = 3; break;
      case 7: dir = 2; break;
      default: break;
    }
  }

  switch (dir)
  {
    case L2R_U2D:  regval |= (0 << 7) | (0 << 6) | (0 << 5); break; /* 从左到右,从上到下 */
    case 1:        regval |= (1 << 7) | (0 << 6) | (0 << 5); break;
    case 2:        regval |= (0 << 7) | (1 << 6) | (0 << 5); break;
    case 3:        regval |= (1 << 7) | (1 << 6) | (0 << 5); break;
    case 4:        regval |= (0 << 7) | (0 << 6) | (1 << 5); break;
    case 5:        regval |= (0 << 7) | (1 << 6) | (1 << 5); break;
    case 6:        regval |= (1 << 7) | (0 << 6) | (1 << 5); break;
    case 7:        regval |= (1 << 7) | (1 << 6) | (1 << 5); break;
    default: break;
  }

  /* 9341 需要 BGR 位(bit3): 我们发的颜色按 R 高位在前的 RGB565, 屏按 BGR 理解;
     5510 不需要(例程只对9341/7789/7796置位), 且方向命令是16位的 0x3600 */
  if (lcddev.id == 0x9341)
  {
    regval |= 0x08;
    lcd_write_reg(0x36, regval);
  }
  else if (lcddev.id == 0x5510)
  {
    lcd_write_reg(0x3600, regval);
  }
  else
  {
    lcd_write_reg(0x36, regval);
  }

  /* 扫描方向若交换了行列, width/height 也要跟着换, 坐标系才自洽 */
  if (regval & 0x20)
  {
    if (lcddev.width < lcddev.height)
    {
      temp = lcddev.width;
      lcddev.width = lcddev.height;
      lcddev.height = temp;
    }
  }
  else
  {
    if (lcddev.width > lcddev.height)
    {
      temp = lcddev.width;
      lcddev.width = lcddev.height;
      lcddev.height = temp;
    }
  }

  /* 把整个屏的可用范围写进地址范围寄存器(0 ~ width-1 / height-1) */
  if (lcddev.id == 0x5510)
  {
    /* NT35510: 每个参数单独写"参数地址" */
    lcd_wr_regno(lcddev.setxcmd);
    lcd_wr_data(0);
    lcd_wr_regno(lcddev.setxcmd + 1);
    lcd_wr_data(0);
    lcd_wr_regno(lcddev.setxcmd + 2);
    lcd_wr_data((lcddev.width - 1) >> 8);
    lcd_wr_regno(lcddev.setxcmd + 3);
    lcd_wr_data((lcddev.width - 1) & 0xFF);
    lcd_wr_regno(lcddev.setycmd);
    lcd_wr_data(0);
    lcd_wr_regno(lcddev.setycmd + 1);
    lcd_wr_data(0);
    lcd_wr_regno(lcddev.setycmd + 2);
    lcd_wr_data((lcddev.height - 1) >> 8);
    lcd_wr_regno(lcddev.setycmd + 3);
    lcd_wr_data((lcddev.height - 1) & 0xFF);
  }
  else
  {
  lcd_wr_regno(lcddev.setxcmd);
  lcd_wr_data(0);
  lcd_wr_data(0);
  lcd_wr_data((lcddev.width - 1) >> 8);
  lcd_wr_data((lcddev.width - 1) & 0xFF);
  lcd_wr_regno(lcddev.setycmd);
  lcd_wr_data(0);
  lcd_wr_data(0);
  lcd_wr_data((lcddev.height - 1) >> 8);
  lcd_wr_data((lcddev.height - 1) & 0xFF);
  }
}

/**
  * @brief  设置窗口: 之后连续写 GRAM 的数据自动在窗口内回卷
  * @note   加速填充的关键 —— 窗口内连发数据不用逐点 set_cursor
  */
void lcd_set_window(uint16_t sx, uint16_t sy, uint16_t width, uint16_t height)
{
  uint16_t twidth = sx + width - 1;
  uint16_t theight = sy + height - 1;

  if (lcddev.id == 0x5510)
  {
    /* NT35510: 每个参数单独写"参数地址" */
    lcd_wr_regno(lcddev.setxcmd);
    lcd_wr_data(sx >> 8);
    lcd_wr_regno(lcddev.setxcmd + 1);
    lcd_wr_data(sx & 0xFF);
    lcd_wr_regno(lcddev.setxcmd + 2);
    lcd_wr_data(twidth >> 8);
    lcd_wr_regno(lcddev.setxcmd + 3);
    lcd_wr_data(twidth & 0xFF);
    lcd_wr_regno(lcddev.setycmd);
    lcd_wr_data(sy >> 8);
    lcd_wr_regno(lcddev.setycmd + 1);
    lcd_wr_data(sy & 0xFF);
    lcd_wr_regno(lcddev.setycmd + 2);
    lcd_wr_data(theight >> 8);
    lcd_wr_regno(lcddev.setycmd + 3);
    lcd_wr_data(theight & 0xFF);
  }
  else
  {
    lcd_wr_regno(lcddev.setxcmd);
    lcd_wr_data(sx >> 8);
    lcd_wr_data(sx & 0xFF);
    lcd_wr_data(twidth >> 8);
    lcd_wr_data(twidth & 0xFF);
    lcd_wr_regno(lcddev.setycmd);
    lcd_wr_data(sy >> 8);
    lcd_wr_data(sy & 0xFF);
    lcd_wr_data(theight >> 8);
    lcd_wr_data(theight & 0xFF);
  }
}

/**
  * @brief  画点 —— 一切绘图的原子操作
  */
void lcd_draw_point(uint16_t x, uint16_t y, uint32_t color)
{
  lcd_set_cursor(x, y);
  lcd_write_ram_prepare();
  LCD->LCD_RAM = color;
}

/**
  * @brief  读点(9341: 第1次dummy, 第2次R+G, 第3次B, 三读拼一个像素)
  * @retval RGB565 颜色; 坐标超范围返回0
  * @note   用于验证"写进去的能读回来"(对比 EEPROM 的读回比对, 同一种验收哲学)
  */
uint32_t lcd_read_point(uint16_t x, uint16_t y)
{
  uint16_t r = 0, g = 0, b = 0;
  if (x >= lcddev.width || y >= lcddev.height) return 0;

  lcd_set_cursor(x, y);
  if (lcddev.id == 0x5510)
  {
    lcd_wr_regno(0x2E00);   /* 5510 读GRAM命令(16位) */
  }
  else
  {
    lcd_wr_regno(0x2E);     /* 9341 读GRAM命令 */
  }

  r = lcd_rd_data();      /* dummy read: 9341 读方向的第一个数据无效 */
  r = lcd_rd_data();      /* 高8位: R(高5) + G(低3) */
  b = lcd_rd_data();      /* 低8位: G(高3) + B(低5) */

  g = r & 0xFF;
  g <<= 8;
  return (((r >> 11) << 11) | ((g >> 10) << 5) | (b >> 11));
}

/**
  * @brief  设置显示方向并配置参数
  * @param  dir: 0=竖屏(240x320) 1=横屏(320x240)
  */
void lcd_display_dir(uint8_t dir)
{
  lcddev.dir = dir;

  if (lcddev.id == 0x5510)
  {
    /* NT35510(4.3寸): 480x800, 命令16位(0x2C00/0x2A00/0x2B00) */
    lcddev.wramcmd = 0x2C00;
    lcddev.setxcmd = 0x2A00;
    lcddev.setycmd = 0x2B00;
    if (dir == 0)          /* 竖屏 */
    {
      lcddev.width  = 480;
      lcddev.height = 800;
    }
    else                   /* 横屏 */
    {
      lcddev.width  = 800;
      lcddev.height = 480;
    }
  }
  else
  {
    /* ILI9341(2.8寸): 240x320, 命令8位 */
    lcddev.wramcmd = 0x2C;
    lcddev.setxcmd = 0x2A;
    lcddev.setycmd = 0x2B;
    if (dir == 0)          /* 竖屏 */
    {
      lcddev.width  = 240;
      lcddev.height = 320;
    }
    else                   /* 横屏 */
    {
      lcddev.width  = 320;
      lcddev.height = 240;
    }
  }

  lcd_scan_dir(DFT_SCAN_DIR);   /* 默认从左到右、从上到下扫描 */
}

/**
  * @brief  全屏填充
  */
void lcd_clear(uint16_t color)
{
  uint32_t index = 0;
  uint32_t totalpoint = lcddev.width;
  totalpoint *= lcddev.height;

  /* ★ 驱动级修复(2026-12-08 真板踩坑): 必须用 set_window 重建"全屏地址范围",
     不能只 set_cursor(0,0)。原因: 5510 的 set_cursor 只写起点不写范围终点,
     而 lcd_fill/set_window 会把列/行范围缩成小盒子且不还原 —— 若上一次
     操作留下了小范围, 这里连发的 totalpoint 个像素会被窗口回卷困在小盒
     内反复涂, 全屏清理静默失效 → 切页后旧页文字残影/重叠。
     set_window(0,0,w,h) 同时写"起点=0,0 + 终点=全屏", 一举归位。
     (IIC_TEST 时代没触发: 它只画一次 demo, 从未出现"小fill→切页clear"序列) */
  lcd_set_window(0, 0, lcddev.width, lcddev.height);
  lcd_write_ram_prepare();
  for (index = 0; index < totalpoint; index++)
  {
    LCD->LCD_RAM = color;
  }
}

/**
  * @brief  矩形区域填充(比逐点画快: 窗口内地址自动回卷)
  */
void lcd_fill(uint16_t sx, uint16_t sy, uint16_t ex, uint16_t ey, uint32_t color)
{
  uint16_t i, j;
  uint16_t xlen = ex - sx + 1;

  for (i = sy; i <= ey; i++)
  {
    lcd_set_window(sx, i, xlen, 1);   /* 一行一个窗口, 行内连发 */
    lcd_write_ram_prepare();
    for (j = 0; j < xlen; j++)
    {
      LCD->LCD_RAM = color;
    }
  }
}

/**
  * @brief  水平线
  */
void lcd_draw_hline(uint16_t x, uint16_t y, uint16_t len, uint16_t color)
{
  if ((len == 0) || (x > lcddev.width) || (y > lcddev.height)) return;
  lcd_fill(x, y, x + len - 1, y, color);
}

/**
  * @brief  任意直线(逐点修正的 Bresenham 思路, 同例程)
  */
void lcd_draw_line(uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2, uint16_t color)
{
  uint16_t t;
  int xerr = 0, yerr = 0, delta_x, delta_y, distance;
  int incx, incy, row, col;

  delta_x = x2 - x1;
  delta_y = y2 - y1;
  row = x1;
  col = y1;

  if (delta_x > 0) incx = 1;
  else if (delta_x == 0) incx = 0;   /* 垂直线 */
  else { incx = -1; delta_x = -delta_x; }

  if (delta_y > 0) incy = 1;
  else if (delta_y == 0) incy = 0;   /* 水平线 */
  else { incy = -1; delta_y = -delta_y; }

  if (delta_x > delta_y) distance = delta_x;
  else distance = delta_y;

  for (t = 0; t <= (uint16_t)(distance + 1); t++)
  {
    lcd_draw_point(row, col, color);
    xerr += delta_x;
    yerr += delta_y;
    if (xerr > distance) { xerr -= distance; row += incx; }
    if (yerr > distance) { yerr -= distance; col += incy; }
  }
}

/**
  * @brief  矩形框(四条线)
  */
void lcd_draw_rectangle(uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2, uint16_t color)
{
  lcd_draw_line(x1, y1, x2, y1, color);
  lcd_draw_line(x1, y1, x1, y2, color);
  lcd_draw_line(x1, y2, x2, y2, color);
  lcd_draw_line(x2, y1, x2, y2, color);
}

/**
  * @brief  内部工具: m 的 n 次方
  */
static uint32_t lcd_pow(uint8_t m, uint8_t n)
{
  uint32_t result = 1;
  while (n--) result *= m;
  return result;
}

/**
  * @brief  显示一个字符
  * @param  size: 12 或 16 (24/32 字库未移植, 传了直接返回)
  * @param  mode: 0=无效点用背景色擦(不透明背景) 1=无效点不动(透明叠加)
  */
void lcd_show_char(uint16_t x, uint16_t y, char chr, uint8_t size, uint8_t mode, uint16_t color)
{
  uint8_t temp, t1, t;
  uint16_t y0 = y;
  uint8_t csize = 0;
  const uint8_t *pfont = 0;

  /* 每个字符占的字节数 = (size/8+((size%8)?1:0)) * (size/2) */
  csize = (size / 8 + ((size % 8) ? 1 : 0)) * (size / 2);
  chr = chr - ' ';      /* ASCII字库从空格开始取模, 偏移量=字符-' ' */

  switch (size)
  {
    case 12: pfont = asc2_1206[(uint8_t)chr]; break;
    case 16: pfont = asc2_1608[(uint8_t)chr]; break;
    default: return;     /* 24/32 未移植 */
  }

  for (t = 0; t < csize; t++)
  {
    temp = pfont[t];
    for (t1 = 0; t1 < 8; t1++)          /* 每字节8个点, 高位在前 */
    {
      if (temp & 0x80) lcd_draw_point(x, y, color);
      else if (mode == 0) lcd_draw_point(x, y, g_back_color);

      temp <<= 1;
      y++;
      if (y >= lcddev.height) return;

      if ((y - y0) == size)   /* 一列画完, 移到下一列 */
      {
        y = y0;
        x++;
        if (x >= lcddev.width) return;
        break;
      }
    }
  }
}

/**
  * @brief  显示字符串(自动换行: 超过 width 就回到行首、y 加一行)
  */
void lcd_show_string(uint16_t x, uint16_t y, uint16_t width, uint16_t height, uint8_t size, char *p, uint16_t color)
{
  uint8_t x0 = (uint8_t)x;
  width += x;
  height += y;

  while ((*p <= '~') && (*p >= ' '))   /* 只处理可见 ASCII */
  {
    if (x >= width) { x = x0; y += size; }
    if (y >= height) break;

    lcd_show_char(x, y, *p, size, 0, color);
    x += size / 2;   /* 字宽 = size/2 */
    p++;
  }
}

/**
  * @brief  显示 len 位十进制数(不足位用空格补齐 → 每次刷新等宽, 不会留残影)
  */
void lcd_show_num(uint16_t x, uint16_t y, uint32_t num, uint8_t len, uint8_t size, uint16_t color)
{
  uint8_t t, temp;
  uint8_t enshow = 0;

  for (t = 0; t < len; t++)
  {
    temp = (uint8_t)((num / lcd_pow(10, len - t - 1)) % 10);
    if (enshow == 0 && t < (len - 1))
    {
      if (temp == 0)
      {
        lcd_show_char(x + (size / 2) * t, y, ' ', size, 0, color);  /* 高位补空格 */
        continue;
      }
      else
      {
        enshow = 1;   /* 碰到第一个非零位, 之后照常显示 */
      }
    }
    lcd_show_char(x + (size / 2) * t, y, (char)(temp + '0'), size, 0, color);
  }
}

/**
  * @brief  ILI9341 寄存器初始化序列(照抄例程 lcd_ex_ili9341_reginit, 数值勿动)
  * @note   内容是电源/Gamma/扫描/像素格式的魔数组合, 手册散落各章,
  *         半夜调不出来的古怪现象多半是这里少了哪行 —— 保存例程原样最稳
  */
static void lcd_ili9341_reg_init(void)
{
  lcd_write_reg(0xCF, 0x00);
  lcd_write_reg(0xED, 0x64);
  lcd_wr_data(0x03);
  lcd_wr_data(0x12);
  lcd_wr_data(0x81);
  lcd_write_reg(0xE8, 0x85);
  lcd_wr_data(0x10);
  lcd_wr_data(0x7A);
  lcd_write_reg(0xCB, 0x39);
  lcd_wr_data(0x2C);
  lcd_wr_data(0x00);
  lcd_wr_data(0x34);
  lcd_wr_data(0x02);
  lcd_write_reg(0xF7, 0x20);
  lcd_write_reg(0xEA, 0x00);
  lcd_wr_data(0x00);
  lcd_write_reg(0xC0, 0x1B);    /* Power control: VRH[5:0] */
  lcd_write_reg(0xC1, 0x01);    /* Power control: SAP/BT */
  lcd_write_reg(0xC5, 0x30);    /* VCM control */
  lcd_wr_data(0x30);
  lcd_write_reg(0xC7, 0xB7);    /* VCM control2 */
  lcd_write_reg(0x36, 0x48);    /* Memory Access Control: 竖屏+RGB(此值会被scan_dir覆盖, 保留无害) */
  lcd_write_reg(0x3A, 0x55);    /* 像素格式: 16位 RGB565 */
  lcd_write_reg(0xB1, 0x00);    /* 帧率 */
  lcd_wr_data(0x1A);
  lcd_write_reg(0xB6, 0x0A);    /* Display Function Control */
  lcd_wr_data(0xA2);
  lcd_write_reg(0xF2, 0x00);    /* 3Gamma Function Disable */
  lcd_write_reg(0x26, 0x01);    /* Gamma curve selected */
  lcd_write_reg(0xE0, 0x0F);    /* Set Gamma 正极性 */
  lcd_wr_data(0x2A);
  lcd_wr_data(0x28);
  lcd_wr_data(0x08);
  lcd_wr_data(0x0E);
  lcd_wr_data(0x08);
  lcd_wr_data(0x54);
  lcd_wr_data(0xA9);
  lcd_wr_data(0x43);
  lcd_wr_data(0x0A);
  lcd_wr_data(0x0F);
  lcd_wr_data(0x00);
  lcd_wr_data(0x00);
  lcd_wr_data(0x00);
  lcd_wr_data(0x00);
  lcd_write_reg(0xE1, 0x00);   /* Set Gamma 负极性 */
  lcd_wr_data(0x15);
  lcd_wr_data(0x17);
  lcd_wr_data(0x07);
  lcd_wr_data(0x11);
  lcd_wr_data(0x06);
  lcd_wr_data(0x2B);
  lcd_wr_data(0x56);
  lcd_wr_data(0x3C);
  lcd_wr_data(0x05);
  lcd_wr_data(0x10);
  lcd_wr_data(0x0F);
  lcd_wr_data(0x3F);
  lcd_wr_data(0x3F);
  lcd_wr_data(0x0F);
  /* 0x2B/0x2A 的初始范围设置被 scan_dir 取代, 略去 */
  lcd_wr_regno(0x11);           /* Exit Sleep */
  HAL_Delay(120);               /* 手册要求: 退出睡眠后等 120ms 再开显示 */
  lcd_wr_regno(0x29);           /* Display On */
}

/**
  * @brief  NT35510(4.3寸官方屏, ID=0x5510, 480x800)寄存器初始化序列
  * @note   照抄正点原子例程 lcd_ex_nt35510_reginit, 数值勿动。
  *         结构: ①解锁进LV2 Page1 ②电源(AVDD/AVEE/VGH/VGL/VCOM)
  *         ③Gamma六页 ④切回LV2 Page0 ⑤分辨率480x800+时序+帧率
  *         ⑥Sleep Out→等120ms→Display On→0x2C00(准备写GRAM)
  *         Gamma的六页(D1xx~D6xx)在例程里逐值完全相同, 故用循环写六遍,
  *         数组已与例程逐值核对 —— 306行手抄压成一个数组, 反而更不易抄错。
  */
static void lcd_nt35510_reg_init(void)
{
  static const uint16_t gamma[52] = {
    0x00,0x37, 0x00,0x53, 0x00,0x79, 0x00,0x97, 0x00,0xB1,
    0x00,0xD5, 0x00,0xF4, 0x01,0x23, 0x01,0x49, 0x01,0x87,
    0x01,0xB6, 0x02,0x00, 0x02,0x3B, 0x02,0x3D, 0x02,0x75,
    0x02,0xB1, 0x02,0xD5, 0x03,0x09, 0x03,0x28, 0x03,0x52,
    0x03,0x6B, 0x03,0x8D, 0x03,0xA2, 0x03,0xBB, 0x03,0xC1,
    0x03,0xC1
  };
  uint8_t page;
  uint8_t i;

  /* ---- ① 解锁: 进入 LV2 Page 1 ---- */
  lcd_write_reg(0xF000, 0x55);
  lcd_write_reg(0xF001, 0xAA);
  lcd_write_reg(0xF002, 0x52);
  lcd_write_reg(0xF003, 0x08);
  lcd_write_reg(0xF004, 0x01);

  /* ---- ② 电源: AVDD/AVEE/VCL/VGH/VGLX/VGL/VCOM ---- */
  lcd_write_reg(0xB600, 0x34);  /* AVDD ratio */
  lcd_write_reg(0xB601, 0x34);
  lcd_write_reg(0xB602, 0x34);
  lcd_write_reg(0xB000, 0x0D);  /* AVDD 5.2V */
  lcd_write_reg(0xB001, 0x0D);
  lcd_write_reg(0xB002, 0x0D);
  lcd_write_reg(0xB700, 0x24);  /* AVEE ratio */
  lcd_write_reg(0xB701, 0x24);
  lcd_write_reg(0xB702, 0x24);
  lcd_write_reg(0xB100, 0x0D);  /* AVEE -5.2V */
  lcd_write_reg(0xB101, 0x0D);
  lcd_write_reg(0xB102, 0x0D);
  lcd_write_reg(0xB800, 0x24);  /* VCL */
  lcd_write_reg(0xB801, 0x24);
  lcd_write_reg(0xB802, 0x24);
  lcd_write_reg(0xB200, 0x00);
  lcd_write_reg(0xB900, 0x24);  /* VGH ratio */
  lcd_write_reg(0xB901, 0x24);
  lcd_write_reg(0xB902, 0x24);
  lcd_write_reg(0xB300, 0x05);  /* VGH 10.2V */
  lcd_write_reg(0xB301, 0x05);
  lcd_write_reg(0xB302, 0x05);
  lcd_write_reg(0xBA00, 0x34);  /* VGLX ratio */
  lcd_write_reg(0xBA01, 0x34);
  lcd_write_reg(0xBA02, 0x34);
  lcd_write_reg(0xB500, 0x0B);  /* VGL_REG -12.6V */
  lcd_write_reg(0xB501, 0x0B);
  lcd_write_reg(0xB502, 0x0B);
  lcd_write_reg(0xBC00, 0x00);  /* VGMP/VGSP 4.5V */
  lcd_write_reg(0xBC01, 0xA3);
  lcd_write_reg(0xBC02, 0x00);
  lcd_write_reg(0xBD00, 0x00);  /* VGMN/VGSN -4.5V */
  lcd_write_reg(0xBD01, 0xA3);
  lcd_write_reg(0xBD02, 0x00);
  lcd_write_reg(0xBE00, 0x00);  /* VCOM -1.25V */
  lcd_write_reg(0xBE01, 0x37);

  /* ---- ③ Gamma: 六页(D1xx~D6xx), 例程六组数值完全一致 ---- */
  for (page = 1U; page <= 6U; page++)
  {
    for (i = 0U; i < 52U; i++)
    {
      lcd_write_reg((uint16_t)(0xD000U | ((uint16_t)page << 8) | i), gamma[i]);
    }
  }

  /* ---- ④ 切回 LV2 Page 0 ---- */
  lcd_write_reg(0xF000, 0x55);
  lcd_write_reg(0xF001, 0xAA);
  lcd_write_reg(0xF002, 0x52);
  lcd_write_reg(0xF003, 0x08);
  lcd_write_reg(0xF004, 0x00);

  /* ---- ⑤ 分辨率480x800 + 时序 + 帧率 ---- */
  lcd_write_reg(0xB000, 0x00);
  lcd_write_reg(0xB001, 0x05);
  lcd_write_reg(0xB002, 0x02);
  lcd_write_reg(0xB003, 0x05);
  lcd_write_reg(0xB004, 0x02);
  lcd_write_reg(0xB600, 0x08);
  lcd_write_reg(0xB500, 0x50);  /* 0x50=480x800 (0x6b是480x854) */
  lcd_write_reg(0xB600, 0x05);  /* Source hold time */
  lcd_write_reg(0xB700, 0x00);  /* Gate EQ control */
  lcd_write_reg(0xB701, 0x00);
  lcd_write_reg(0xB800, 0x01);  /* Source EQ control (Mode 2) */
  lcd_write_reg(0xB801, 0x05);
  lcd_write_reg(0xB802, 0x05);
  lcd_write_reg(0xB803, 0x05);
  lcd_write_reg(0xBC00, 0x02);  /* 2-dot inversion */
  lcd_write_reg(0xBC01, 0x00);
  lcd_write_reg(0xBC02, 0x00);
  lcd_write_reg(0xCC00, 0x03);  /* BOE setting (default) */
  lcd_write_reg(0xCC01, 0x00);
  lcd_write_reg(0xCC02, 0x00);
  lcd_write_reg(0xBD00, 0x01);  /* Frame rate */
  lcd_write_reg(0xBD01, 0x84);
  lcd_write_reg(0xBD02, 0x07);
  lcd_write_reg(0xBD03, 0x31);
  lcd_write_reg(0xBD04, 0x00);
  lcd_write_reg(0xBA00, 0x01);
  lcd_write_reg(0xFF00, 0xAA);
  lcd_write_reg(0xFF01, 0x55);
  lcd_write_reg(0xFF02, 0x25);
  lcd_write_reg(0xFF03, 0x01);
  lcd_write_reg(0x3600, 0x40);  /* Timing control */
  lcd_write_reg(0x3500, 0x00);
  lcd_write_reg(0x3A00, 0x05);  /* 像素格式: 16位 RGB565 */

  /* ---- ⑥ 退出睡眠 → 开显示 ---- */
  lcd_wr_regno(0x1100);         /* Sleep Out */
  HAL_Delay(120);
  lcd_wr_regno(0x2900);         /* Display On */
  HAL_Delay(10);
  lcd_wr_regno(0x2C00);         /* 准备写GRAM(例程收尾习惯) */
}

/**
  * @brief  LCD 总初始化: 读 ID → 9341 则跑初始化序列 → 竖屏 → 亮背光 → 清屏
  * @note   前提: CubeMX 已把 FSMC 配好并在 main 里调过 MX_FSMC_Init()
  *         (没配 FSMC 就调本函数 → 访问 0x6C000000 无人应答, HardFault)
  *         本函数沉默(分层规矩): ID 读出来放 lcddev.id, 打印归 main.c。
  *         探测链: 0xD3(9341) → 0x04(7789) → 解锁+0xC500/C501(5510);
  *         认出9341/5510跑各自初始化序列; 都不认识才盲初始化刷红屏诊断
  *         (写/读两条路径独立, 见README Q12)。背光在开头就点亮(供电锚点)。
  */
void lcd_init(void)
{
  LCD_BL(1);        /* 先点亮背光(PB0拉高): "模块供上电没有"的第一目击证据 */
  HAL_Delay(50);    /* 例程在 FSMC 配好后等 50ms 再摸屏(上电稳定) */

  /* ---- 读 ID: 第一句"喊一声听应答" ----
     0xD3 = ILI9341 的 "Read ID4" 命令; 回 4 字节: dummy,0x00,0x93,0x41 */
  lcd_wr_regno(0xD3);
  lcddev.id  = lcd_rd_data();         /* dummy read: 读方向第一个数据无效 */
  lcddev.id  = lcd_rd_data();         /* 0x00 */
  lcddev.id  = lcd_rd_data();         /* 0x93 */
  lcddev.id <<= 8;
  lcddev.id |= lcd_rd_data();         /* 0x41 → 0x9341 */

  if (lcddev.id != 0x9341)   /* 不是 9341: 顺手探一下是不是 ST7789(0x04→0x8552) */
  {
    lcd_wr_regno(0x04);
    lcddev.id  = lcd_rd_data();       /* dummy */
    lcddev.id  = lcd_rd_data();       /* 0x85 */
    lcddev.id  = lcd_rd_data();      /* 0x85 */
    lcddev.id <<= 8;
    lcddev.id |= lcd_rd_data();      /* 0x52 → 0x8552(ST7789, 本版未带其初始化序列) */
  }

  if (lcddev.id != 0x9341 && lcddev.id != 0x7789)   /* 再探 NT35510: ID藏在锁后面 */
  {
    /* NT35510 要先发5条解锁命令(打开LV2 Page1), 才能从0xC500/0xC501读出ID */
    lcd_write_reg(0xF000, 0x0055);
    lcd_write_reg(0xF001, 0x00AA);
    lcd_write_reg(0xF002, 0x0052);
    lcd_write_reg(0xF003, 0x0008);
    lcd_write_reg(0xF004, 0x0001);
    lcd_wr_regno(0xC500);
    lcddev.id  = lcd_rd_data();      /* 低8位: 0x55 */
    lcddev.id <<= 8;
    lcd_wr_regno(0xC501);
    lcddev.id |= lcd_rd_data();      /* 高8位: 0x10 → 0x5510 */
    HAL_Delay(5);    /* 例程在此等5ms(对1963类屏是软复位等待), 对5510无害 */
  }

  /* ---- 按认出的屏型跑对应初始化序列 ---- */
  if (lcddev.id == 0x9341)
  {
    lcd_ili9341_reg_init();
  }
  else if (lcddev.id == 0x5510)
  {
    lcd_nt35510_reg_init();          /* 4.3寸官方屏, 本板实测 */
  }
  else
  {
    /* ---- 盲初始化诊断(写路径试探): 写和读是两条独立路径 ----
       完全不认识的屏: 盲跑9341序列+刷红 —— 屏变红=写路径通(屏型另有问题),
       屏白/黑=写入落空(总线/供电); id 不伪装, main.c 按真实id解释 */
    lcd_ili9341_reg_init();
    lcd_display_dir(0);
    lcd_clear(RED);
    lcd_show_string(0, 150, 240, 16, 16, "BLIND INIT - WRITE PATH OK", BLACK);
    return;
  }

  lcd_display_dir(0);   /* 竖屏(9341:240x320 / 5510:480x800), 内部配方向与范围 */
  lcd_clear(WHITE);     /* 清成白底, 主角登场(背光已在函数开头点亮) */
}

/* ==================== 应用层演示函数 ====================
   lcd_boot_demo/lcd_show_heartbeat 曾因 main.c 编码损坏而"破例"搬来 lcd.c;
   2026-12-01 main.c 已整体重写修复(编码还原), 函数留在 lcd.c 是因为其
   布局常量与驱动内聚, 没有搬回的必要。
   布局全部用 lcddev.width/height 自适应: 9341(240x320)/5510(480x800)都成立 */

/**
  * @brief  屏是否已认出并初始化完成(ILI9341/NT35510)
  * @retval 1=可用  0=未初始化或未知屏型
  * @note   应用层统一用这个判断, 别在各处散落 id 比较 —— 认屏的真相只有一处
  */
uint8_t lcd_ready(void)
{
  return (uint8_t)((lcddev.id == 0x9341U) || (lcddev.id == 0x5510U));
}

#define LCD_DEMO_HB_NUM_X  88U   /* "Heartbeat:"标签(16号字宽80px)之后接计数的x起点 */

/**
  * @brief  开机演示: lcd_init + 打印ID + 画自适应测试画面
  * @note   画面 = 标题 + 红绿蓝三色带 + "Heartbeat:"标签 + 按键说明 +
  *         右下角读回自检像素(EEPROM"读回比对"的LCD版)
  */
void lcd_boot_demo(void)
{
  lcd_init();
  printf("[LCD] ID=0x%04X\r\n", (unsigned)lcddev.id);

  if (lcd_ready())
  {
    lcd_show_string(0, 0, lcddev.width, 16, 16, "STM32F103 + FSMC LCD", BLACK);
    lcd_fill(0, 40, (uint16_t)(lcddev.width / 3U - 1U), 99, RED);                  /* 三色带各占1/3宽 */
    lcd_fill((uint16_t)(lcddev.width / 3U), 40, (uint16_t)(lcddev.width * 2U / 3U - 1U), 99, GREEN);
    lcd_fill((uint16_t)(lcddev.width * 2U / 3U), 40, (uint16_t)(lcddev.width - 1U), 99, BLUE);
    lcd_show_string(0, 120, lcddev.width, 16, 16, "Heartbeat:", BLACK);
    lcd_show_string(0, 160, lcddev.width, 16, 16, "KEY_UP: EEPROM write 32B", BLACK);
    lcd_show_string(0, 180, lcddev.width, 16, 16, "KEY0: EEPROM read back", BLACK);

    /* 读路径自检: 写一个已知像素再读回来; 像素放右下角, 不压文字和色带 */
    lcd_draw_point((uint16_t)(lcddev.width - 10U), (uint16_t)(lcddev.height - 10U), 0x1234);
    printf("[LCD] controller live. readback test: wrote 0x1234, read 0x%04lX\r\n",
           (unsigned long)lcd_read_point((uint16_t)(lcddev.width - 10U), (uint16_t)(lcddev.height - 10U)));
  }
  else
  {
    printf("[LCD] ID 0x%04X not recognized (support ILI9341/NT35510).\r\n",
           (unsigned)lcddev.id);
  }
}

/**
  * @brief  心跳计数上屏(主循环每10秒调一次)
  * @note   只刷数字不重画标签; 10位等宽刷新不留残影; 屏没认出时自动跳过
  */
void lcd_show_heartbeat(uint32_t count)
{
  if (lcd_ready())
  {
    lcd_show_num(LCD_DEMO_HB_NUM_X, 120, count, 10U, 16U, RED);
  }
}
