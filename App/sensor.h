/**
  ******************************************************************************
  * @file    sensor.h
  * @brief   采集调度(App层) —— env_data 的唯一写者
  ******************************************************************************
  * @note    架构角色(系统架构与软件架构.md §1.3/§2.3):
  *          本模块按各自节拍调用 Bsp 驱动, 把结果写进 env_data;
  *          menu/alarm/report/(未来的SD)全是读者, 互相不认识。
  *          "唯一写者"是全项目最重要的纪律 —— 它让"加一个消费者"
  *          从"改 N 个文件"降为"include 一个头文件"。
  ******************************************************************************
  */
#ifndef __SENSOR_H__
#define __SENSOR_H__

#include "main.h"
#include "data.h"

#ifdef __cplusplus
extern "C" {
#endif

void                sensor_init(void);      /* 各传感器 init(开机一次) */
void                sensor_service(void);   /* 主循环喂: 各传感器按自身节拍采集 */
const env_data_t   *sensor_get(void);       /* 读数据中枢(随时可读, 不碰硬件) */

#ifdef __cplusplus
}
#endif

#endif /* __SENSOR_H__ */
