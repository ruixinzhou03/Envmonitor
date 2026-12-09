/**
  ******************************************************************************
  * @file    sensor.c
  * @brief   采集调度: DHT11(2s) ... M5 起加光照(200ms)
  ******************************************************************************
  * @note    节拍依据(必读 §3.3 时间片预算表): DHT11 手册规定两次读取
  *          ≥1s, 取 2s 留裕量; 每个"该我了?"判断都是同一个时间片模板。
  *          读取失败(校验不过/超时)不清旧值 —— env_data 保留最后一次
  *          好数据, 但超过 6s 没有新数据就把 valid 位摘掉(页面显示 --),
  *          "数据多老"和"数据好不好"是两个正交问题, 都要照顾。
  ******************************************************************************
  */
#include "sensor.h"
#include "dht11.h"

static env_data_t s_env;                    /* 数据中枢本体(模块私有) */
static uint32_t   s_th_last = 0U;          /* 温湿度上次尝试读取时刻 */

#define TH_PERIOD_MS   2000U                /* DHT11 采集周期 */
#define TH_STALE_MS    6000U                /* 超过 6s 无新数据 = 陈旧, 摘 valid */

void sensor_init(void)
{
    dht11_init();
    /* s_env 是静态变量, 上电天然零初始化(全 0 + valid=0), 无需手工清 */
}

void sensor_service(void)
{
    uint32_t now = HAL_GetTick();
    int16_t  t;
    uint16_t h;

    /* ---- 温湿度: 2s 节拍 ---- */
    if ((now - s_th_last) >= TH_PERIOD_MS)
    {
        s_th_last = now;
        if (dht11_read(&t, &h) != 0U)
        {
            s_env.temp_x10 = t;
            s_env.humi_x10 = h;
            s_env.tick_ms  = now;
            s_env.valid   |= ENV_VALID_TH;
        }
    }

    /* ---- 陈旧检测: 好数据也会过期 ---- */
    if (((s_env.valid & ENV_VALID_TH) != 0U)
        && ((now - s_env.tick_ms) > TH_STALE_MS))
    {
        s_env.valid &= (uint8_t)~ENV_VALID_TH;
    }
}

const env_data_t *sensor_get(void)
{
    return (const env_data_t *)&s_env;
}
