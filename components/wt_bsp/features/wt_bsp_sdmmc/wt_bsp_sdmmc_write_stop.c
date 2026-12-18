/**
 * @file wt_bsp_sdmmc_write_stop.c
 * @brief Explicit CMD12 after multi-block writes to mounted native SD cards.
 */

/* ==================== [Includes] ========================================== */

#include "wt_bsp_sdmmc_write_stop.h"
#include "driver/sdmmc_host.h"
#include "esp_private/sd_host_private.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "sd_protocol_defs.h"
#include "sdmmc_cmd.h"

/* ==================== [Defines] =========================================== */

/* SD card CURRENT_STATE values. The v6.1 tag has no names for these states. */
#define WT_BSP_SD_R1_STATE_DATA 5
#define WT_BSP_SD_R1_STATE_RCV  6

/* ==================== [Typedefs] ========================================== */

typedef struct {
    const sdmmc_card_t *card;
    const sdmmc_command_t *command;
    esp_err_t first_error;
    bool armed;
    bool auto_stop_disabled;
} write_context_t;

/* ==================== [Static Prototypes] ================================= */

static esp_err_t write_stop_transaction(int slot, sdmmc_command_t *cmd);
static SemaphoreHandle_t get_transaction_mutex(void);
static esp_err_t send_write_stop(sd_host_slot_handle_t slot, uint32_t timeout_ms);
static void recover_write(sd_host_slot_handle_t slot, const sdmmc_card_t *card, uint32_t timeout_ms);

/* Match the SDK declarations at compile time. The two host hooks use the
 * ESP-IDF 6.1 private SDMMC ABI and must be checked when updating the SDK. */
extern __typeof__(sdmmc_write_sectors) __real_sdmmc_write_sectors, __wrap_sdmmc_write_sectors;
extern __typeof__(sd_host_slot_sdmmc_do_transaction)
    __real_sd_host_slot_sdmmc_do_transaction, __wrap_sd_host_slot_sdmmc_do_transaction;
extern __typeof__(sd_host_slot_start_command) __real_sd_host_slot_start_command, __wrap_sd_host_slot_start_command;

/* ==================== [Static Variables] ================================== */

static StaticSemaphore_t s_transaction_mutex_storage;
static SemaphoreHandle_t s_transaction_mutex;
static portMUX_TYPE s_mutex_init_lock = portMUX_INITIALIZER_UNLOCKED;
static _Thread_local write_context_t *s_write;

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

void wt_bsp_sdmmc_enable_explicit_write_stop(sdmmc_card_t *card)
{
    if (card->is_mem && !card->is_mmc && !card->is_sdio &&
        !(card->host.flags & SDMMC_HOST_FLAG_SPI) && card->host.do_transaction == sdmmc_host_do_transaction) {
        card->host.do_transaction = write_stop_transaction;
    }
}

esp_err_t __wrap_sdmmc_write_sectors(sdmmc_card_t *card, const void *src, size_t start_block, size_t block_count)
{
    if (card == NULL || card->host.do_transaction != write_stop_transaction) {
        return __real_sdmmc_write_sectors(card, src, start_block, block_count);
    }

    write_context_t context = { .card = card };
    write_context_t *previous = s_write;
    s_write = &context;
    const esp_err_t result = __real_sdmmc_write_sectors(card, src, start_block, block_count);
    s_write = previous;

    /* Some 6.1 versions replace the failed write's error with the result of
     * querying how many blocks the card accepted. Preserve the write error. */
    return context.first_error != ESP_OK ? context.first_error : result;
}

esp_err_t __wrap_sd_host_slot_sdmmc_do_transaction(sd_host_slot_handle_t slot, sdmmc_command_t *cmd)
{
    SemaphoreHandle_t mutex = get_transaction_mutex();
    if (mutex == NULL || xSemaphoreTake(mutex, portMAX_DELAY) != pdTRUE) {
        return ESP_ERR_INVALID_STATE;
    }

    /* Both controller slots take this outer lock. Stock releases its own
     * controller mutex between CMD25 and CMD12. Only arm the start hook when
     * this layer can supervise the follow-up command. */
    write_context_t *write = s_write != NULL && s_write->command != NULL && s_write->command == cmd ? s_write : NULL;
    if (write != NULL) {
        write->armed = true;
        write->auto_stop_disabled = false;
    }
    const esp_err_t result = __real_sd_host_slot_sdmmc_do_transaction(slot, cmd);
    if (write != NULL) {
        write->armed = false;
        if (write->auto_stop_disabled) {
            if (result == ESP_OK && cmd->error == ESP_OK) {
                cmd->error = send_write_stop(slot, cmd->timeout_ms);
            }
            if (result != ESP_OK || cmd->error != ESP_OK) {
                recover_write(slot, write->card, cmd->timeout_ms);
            }
        }
    }

    xSemaphoreGive(mutex);
    return result;
}

esp_err_t __wrap_sd_host_slot_start_command(sd_host_sdmmc_slot_t *slot, sdmmc_hw_cmd_t cmd, uint32_t arg)
{
    if (s_write != NULL && s_write->armed && slot != NULL && slot->slot_id == s_write->card->host.slot &&
        cmd.cmd_index == MMC_WRITE_BLOCK_MULTIPLE && cmd.data_expected && cmd.rw && cmd.send_auto_stop) {
        cmd.send_auto_stop = 0;
        s_write->auto_stop_disabled = true;
    }
    return __real_sd_host_slot_start_command(slot, cmd, arg);
}

/* ==================== [Static Functions] ================================== */

static esp_err_t write_stop_transaction(int slot, sdmmc_command_t *cmd)
{
    if (s_write == NULL || slot != s_write->card->host.slot ||
        (cmd->opcode != MMC_WRITE_BLOCK_MULTIPLE && cmd->opcode != MMC_WRITE_BLOCK_SINGLE)) {
        return sdmmc_host_do_transaction(slot, cmd);
    }

    /* The protocol may split a user write into multiple host writes. Prevent
     * later data transfers if it has mistaken recovery for success. */
    if (s_write->first_error != ESP_OK) {
        return s_write->first_error;
    }
    if (cmd->opcode != MMC_WRITE_BLOCK_MULTIPLE || cmd->data == NULL || cmd->datalen <= cmd->blklen ||
        (cmd->flags & SCF_CMD_READ)) {
        return sdmmc_host_do_transaction(slot, cmd);
    }

    s_write->command = cmd;
    const esp_err_t result = sdmmc_host_do_transaction(slot, cmd);
    s_write->command = NULL;
    s_write->first_error = result != ESP_OK ? result : cmd->error;
    return result;
}

static SemaphoreHandle_t get_transaction_mutex(void)
{
    portENTER_CRITICAL(&s_mutex_init_lock);
    if (s_transaction_mutex == NULL) {
        s_transaction_mutex = xSemaphoreCreateMutexStatic(&s_transaction_mutex_storage);
    }
    SemaphoreHandle_t mutex = s_transaction_mutex;
    portEXIT_CRITICAL(&s_mutex_init_lock);
    return mutex;
}

static esp_err_t send_write_stop(sd_host_slot_handle_t slot, uint32_t timeout_ms)
{
    sdmmc_command_t stop = {
        .opcode = MMC_STOP_TRANSMISSION,
        .flags = SCF_CMD_AC | SCF_RSP_R1B | SCF_WAIT_BUSY,
        .timeout_ms = timeout_ms,
    };
    const esp_err_t result = __real_sd_host_slot_sdmmc_do_transaction(slot, &stop);
    return result != ESP_OK ? result : stop.error;
}

static void recover_write(sd_host_slot_handle_t slot, const sdmmc_card_t *card, uint32_t timeout_ms)
{
    /* After an incomplete write or an unsuccessful stop, some 6.1 protocol
     * versions cannot bring an open-ended write back to the transfer state. */
    sdmmc_command_t status = {
        .opcode = MMC_SEND_STATUS,
        .arg = MMC_ARG_RCA(card->rca),
        .flags = SCF_CMD_AC | SCF_RSP_R1,
        .timeout_ms = timeout_ms,
    };
    const esp_err_t result = __real_sd_host_slot_sdmmc_do_transaction(slot, &status);
    if (result == ESP_OK && status.error == ESP_OK) {
        const int state = MMC_R1_CURRENT_STATE(status.response);
        if (state == WT_BSP_SD_R1_STATE_DATA || state == WT_BSP_SD_R1_STATE_RCV) {
            (void)send_write_stop(slot, timeout_ms);
        }
    }
}
