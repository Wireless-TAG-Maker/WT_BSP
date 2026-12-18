/**
 * @file wt_bsp.h
 * @author cangyu (sky.kirto@qq.com)
 * @brief Wireless-Tag BSP 组件的公共入口。
 * @version 0.1
 * @date 2026-05-11
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

#ifndef __WT_BSP_H__
#define __WT_BSP_H__

/* ==================== [Includes] ========================================== */

#include "sdkconfig.h"
#include "wt_bsp_board.h"
#include "wt_bsp_board_devices.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== [Defines] =========================================== */

/**
 * @brief WT BSP 软件版本字符串，格式为“主版本.次版本.修订号”。
 */
#define WT_BSP_VERSION "2.0.0"

/* ==================== [Typedefs] ========================================== */

/* ==================== [Global Prototypes] ================================= */

/**
 * @brief 初始化当前板卡的信息和已启用的设备。
 *
 * @return 成功或已初始化时返回 ESP_OK，否则返回初始化或待清理状态的错误码。
 * @note 应用需串行调用 BSP 的初始化和清理接口。
 */
esp_err_t wt_bsp_init(void);

/**
 * @brief 释放板卡资源。
 *
 * @return 成功时返回 ESP_OK，尚未持有板卡资源时返回 ESP_ERR_INVALID_ARG。
 * @return 清理失败时返回相应设备的错误码。
 * @note 调用前停止使用所有借用句柄，清理失败后可重试。
 */
esp_err_t wt_bsp_deinit(void);

/**
 * @brief 获取已初始化的板卡信息句柄。
 *
 * @return 借用的板卡信息句柄，有效至开始清理。BSP 未就绪时返回 NULL。
 */
wt_bsp_board_t wt_bsp_get_board(void);

/**
 * @brief 查找已初始化的板载设备，由调用者传给对应 feature 的接口。
 *
 * @param[in] id 由板级注册名生成的枚举，例如 WT_BSP_DEVICE_SDMMC。
 * @return 借用的 feature 句柄，有效至开始清理。设备当前不可用时返回 NULL。
 */
void *wt_bsp_get_handle(wt_bsp_device_id_t id);

/* ==================== [Macros] ============================================ */

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif // __WT_BSP_H__
