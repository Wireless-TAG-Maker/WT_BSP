/**
 * @file wt_bsp_sdmmc_write_stop.h
 * @brief Internal SD card write-stop compatibility hook.
 */

#ifndef WT_BSP_SDMMC_WRITE_STOP_H
#define WT_BSP_SDMMC_WRITE_STOP_H

/* ==================== [Includes] ========================================== */

#include "sd_protocol_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/* ==================== [Global Prototypes] ================================= */

/**
 * @brief Use explicit CMD12 for multi-block writes on the mounted SD card's slot.
 *
 * @param[in,out] card Non-NULL mounted card owned by ESP-IDF until unmount.
 *                     Call before sharing the mount with other tasks.
 *
 * @note Only native SD memory cards using the standard SDMMC host are updated.
 *       The handler lives on the card until unmount. SPI, MMC and SDIO keep
 *       their original transaction handlers.
 */
void wt_bsp_sdmmc_enable_explicit_write_stop(sdmmc_card_t *card);

/* ==================== [Macros] ============================================ */

#ifdef __cplusplus
}
#endif

#endif // WT_BSP_SDMMC_WRITE_STOP_H
