/**
 * @file sdcard_sink.c
 * @author Wireless-Tag
 * @brief 将字节数据送入缓冲区，由写卡任务写入已挂载的 SD 卡。
 * @version 0.1
 * @date 2026-11-27
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "sdcard_sink.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "esp_timer.h"

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

enum {
    SINK_COMMAND_NONE,
    SINK_COMMAND_PATCH,
    SINK_COMMAND_FINISH,
    SINK_COMMAND_ABORT,
};

/* ==================== [Static Prototypes] ================================= */

static esp_err_t check_available_path(const char *path);
static bool ranges_overlap(const void *first, size_t first_size, const void *second, size_t second_size);
static esp_err_t check_write(media_sdcard_sink_t *sink, const void *data, size_t size);
static esp_err_t consume_bytes(void *context, const wt_pipeline_data_t *input);
static esp_err_t send_command(media_sdcard_sink_t *sink, unsigned command, size_t offset,
                              const void *data, size_t size);
static esp_err_t writer_status(media_sdcard_sink_t *sink);
static void writer_task(void *context);
static void report_result(media_sdcard_sink_t *sink, esp_err_t status, bool done);
static void release_runtime(media_sdcard_sink_t *sink);
static esp_err_t patch_file(media_sdcard_sink_t *sink);
static esp_err_t finish_file(media_sdcard_sink_t *sink);
static esp_err_t flush_staging(media_sdcard_sink_t *sink);
static esp_err_t close_file(media_sdcard_sink_t *sink, esp_err_t prior_result);

/* ==================== [Static Variables] ================================== */

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

esp_err_t media_sdcard_sink_open(media_sdcard_sink_t *sink, const char *temporary_path,
                                 const char *completed_path, const media_sdcard_sink_config_t *config)
{
    if (sink == NULL || temporary_path == NULL || completed_path == NULL || config == NULL ||
            *temporary_path == '\0' || *completed_path == '\0' || strcmp(temporary_path, completed_path) == 0 ||
            config->staging == NULL || config->staging_capacity < MEDIA_SDCARD_SINK_SECTOR_BYTES ||
            config->stream_storage == NULL || config->stream_storage_size <= sizeof(configMESSAGE_BUFFER_LENGTH_TYPE) ||
            config->task_stack == NULL || config->task_stack_size < configMINIMAL_STACK_SIZE ||
            config->task_stack_size > UINT32_MAX || config->task_priority >= configMAX_PRIORITIES ||
            (config->pin_task && (config->task_core_id < 0 || config->task_core_id >= configNUMBER_OF_CORES))) {
        return ESP_ERR_INVALID_ARG;
    }
    if (sink->task != NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    const size_t write_batch_bytes = config->write_batch_bytes != 0 ?
                                     config->write_batch_bytes : MEDIA_SDCARD_SINK_SECTOR_BYTES;
    if (write_batch_bytes % MEDIA_SDCARD_SINK_SECTOR_BYTES != 0 ||
            write_batch_bytes > config->staging_capacity ||
            ranges_overlap(config->staging, write_batch_bytes,
                           config->stream_storage, config->stream_storage_size) ||
            ranges_overlap(config->task_stack, config->task_stack_size,
                           config->staging, write_batch_bytes) ||
            ranges_overlap(config->task_stack, config->task_stack_size,
                           config->stream_storage, config->stream_storage_size)) {
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t status = check_available_path(completed_path);
    if (status != ESP_OK) {
        return status;
    }
    /* 独占创建临时文件，名称冲突时由调用方另选文件名。 */
    const int fd = open(temporary_path, O_CREAT | O_EXCL | O_WRONLY, 0666);
    if (fd < 0) {
        return ESP_FAIL;
    }

    *sink = (media_sdcard_sink_t){
        .temporary_path = temporary_path,
        .completed_path = completed_path,
        .staging = config->staging,
        .write_batch_bytes = write_batch_bytes,
        .stream_storage = config->stream_storage,
        .stream_storage_size = config->stream_storage_size,
        .fd = fd,
        .control_lock = portMUX_INITIALIZER_UNLOCKED,
    };
    /* 字节流缓冲区由调用方提供，生产者复制数据后即可归还上游缓冲区。 */
    sink->stream = xStreamBufferCreateStatic(config->stream_storage_size, 1, config->stream_storage,
                                             &sink->stream_state);
    sink->work_ready = xSemaphoreCreateBinaryStatic(&sink->work_ready_state);
    sink->producer_ready = xSemaphoreCreateBinaryStatic(&sink->producer_ready_state);
    if (sink->stream != NULL && sink->work_ready != NULL && sink->producer_ready != NULL) {
        const BaseType_t core = config->pin_task ? config->task_core_id : tskNO_AFFINITY;
        sink->task = xTaskCreateStaticPinnedToCore(writer_task, "media_sdcard", (uint32_t)config->task_stack_size,
                                                    sink, config->task_priority, config->task_stack,
                                                    &sink->task_state, core);
        if (sink->task != NULL) {
            return ESP_OK;
        }
    }

    close_file(sink, ESP_ERR_NO_MEM);
    release_runtime(sink);
    return ESP_ERR_NO_MEM;
}

esp_err_t media_sdcard_sink_write(media_sdcard_sink_t *sink, const void *data, size_t size)
{
    esp_err_t status = check_write(sink, data, size);
    if (status != ESP_OK) {
        return status;
    }
    if (size > (size_t)INT32_MAX - sink->stats.bytes_written) {
        return ESP_ERR_INVALID_SIZE;
    }

    const uint8_t *next = data;
    size_t remaining = size;
    while (remaining != 0) {
        status = writer_status(sink);
        if (status != ESP_OK) {
            return status;
        }

        /* 等待独立信号，写卡失败且无法腾出空间时也能唤醒生产者。 */
        const size_t sent = xStreamBufferSend(sink->stream, next, remaining, 0);
        if (sent == 0) {
            const int64_t started = esp_timer_get_time();
            xSemaphoreTake(sink->producer_ready, portMAX_DELAY);
            sink->stats.producer_wait_us += esp_timer_get_time() - started;
            continue;
        }
        next += sent;
        remaining -= sent;
        const size_t buffered = xStreamBufferBytesAvailable(sink->stream);
        if (buffered > sink->stats.peak_buffered_bytes) {
            sink->stats.peak_buffered_bytes = buffered;
        }
        xSemaphoreGive(sink->work_ready);
    }

    status = writer_status(sink);
    if (status == ESP_OK) {
        sink->stats.bytes_written += size;
    }
    return status;
}

esp_err_t media_sdcard_sink_write_at(media_sdcard_sink_t *sink, size_t offset, const void *data, size_t size)
{
    const esp_err_t status = check_write(sink, data, size);
    if (status != ESP_OK) {
        return status;
    }
    if (offset > sink->stats.bytes_written || size > sink->stats.bytes_written - offset) {
        return ESP_ERR_INVALID_SIZE;
    }
    return size == 0 ? ESP_OK : send_command(sink, SINK_COMMAND_PATCH, offset, data, size);
}

wt_pipeline_sink_t media_sdcard_sink_node(media_sdcard_sink_t *sink)
{
    if (sink == NULL) {
        return (wt_pipeline_sink_t){0};
    }
    return (wt_pipeline_sink_t){
        .node.context = sink,
        .consume = consume_bytes,
    };
}

esp_err_t media_sdcard_sink_finish(media_sdcard_sink_t *sink)
{
    if (sink == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    return sink->task != NULL ? send_command(sink, SINK_COMMAND_FINISH, 0, NULL, 0) : ESP_ERR_INVALID_STATE;
}

esp_err_t media_sdcard_sink_abort(media_sdcard_sink_t *sink)
{
    if (sink == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    return sink->task != NULL ? send_command(sink, SINK_COMMAND_ABORT, 0, NULL, 0) : ESP_OK;
}

media_sdcard_sink_stats_t media_sdcard_sink_get_stats(const media_sdcard_sink_t *sink)
{
    return sink != NULL && sink->task == NULL ? sink->stats : (media_sdcard_sink_stats_t){0};
}

/* ==================== [Static Functions] ================================== */

static esp_err_t check_available_path(const char *path)
{
    struct stat existing;
    if (stat(path, &existing) == 0) {
        errno = EEXIST;
        return ESP_FAIL;
    }
    return errno == ENOENT ? ESP_OK : ESP_FAIL;
}

static bool ranges_overlap(const void *first, size_t first_size, const void *second, size_t second_size)
{
    const uintptr_t a = (uintptr_t)first;
    const uintptr_t b = (uintptr_t)second;
    return a <= b ? b - a < first_size : a - b < second_size;
}

static esp_err_t check_write(media_sdcard_sink_t *sink, const void *data, size_t size)
{
    if (sink == NULL || (data == NULL && size != 0)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (sink->task == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (size > (size_t)INT32_MAX) {
        return ESP_ERR_INVALID_SIZE;
    }
    if (size != 0 && (ranges_overlap(data, size, sink->staging, sink->write_batch_bytes) ||
                      ranges_overlap(data, size, sink->stream_storage, sink->stream_storage_size))) {
        return ESP_ERR_INVALID_ARG;
    }
    return writer_status(sink);
}

static esp_err_t consume_bytes(void *context, const wt_pipeline_data_t *input)
{
    return input != NULL ? media_sdcard_sink_write(context, input->data, input->size) : ESP_ERR_INVALID_ARG;
}

static esp_err_t send_command(media_sdcard_sink_t *sink, unsigned command, size_t offset,
                              const void *data, size_t size)
{
    const bool closing = command != SINK_COMMAND_PATCH;
    const int64_t started = esp_timer_get_time();
    taskENTER_CRITICAL(&sink->control_lock);
    if (!sink->done && sink->result == ESP_OK) {
        sink->command = command;
        sink->command_us = started;
        sink->patch_offset = offset;
        sink->patch_data = data;
        sink->patch_size = size;
    }
    taskEXIT_CRITICAL(&sink->control_lock);
    xSemaphoreGive(sink->work_ready);

    esp_err_t status;
    int result_errno;
    for (;;) {
        taskENTER_CRITICAL(&sink->control_lock);
        const bool complete = sink->done || (!closing && sink->command == SINK_COMMAND_NONE);
        status = sink->result;
        result_errno = sink->result_errno;
        taskEXIT_CRITICAL(&sink->control_lock);
        if (complete) {
            break;
        }
        xSemaphoreTake(sink->producer_ready, portMAX_DELAY);
    }

    if (closing) {
        /* 收到完成信号后，写卡任务仍可能在另一核运行。等它挂起再回收静态资源。 */
        while (eTaskGetState(sink->task) != eSuspended) {
            vTaskDelay(1);
        }
        vTaskDelete(sink->task);
        release_runtime(sink);
    }
    if (status != ESP_OK) {
        errno = result_errno;
    }
    return status;
}

static esp_err_t writer_status(media_sdcard_sink_t *sink)
{
    taskENTER_CRITICAL(&sink->control_lock);
    const esp_err_t status = sink->result;
    const int result_errno = sink->result_errno;
    taskEXIT_CRITICAL(&sink->control_lock);
    if (status != ESP_OK) {
        errno = result_errno;
    }
    return status;
}

static void writer_task(void *context)
{
    media_sdcard_sink_t *sink = context;
    esp_err_t status;
    for (;;) {
        taskENTER_CRITICAL(&sink->control_lock);
        const unsigned command = sink->command;
        taskEXIT_CRITICAL(&sink->control_lock);
        if (command == SINK_COMMAND_ABORT) {
            status = close_file(sink, ESP_OK);
            break;
        }

        /* 回写后可能从扇区中间续写，先填齐该扇区，再按整扇区批量写入。 */
        const size_t batch_start = sink->file_position - sink->staged_bytes;
        const size_t sector_offset = batch_start % MEDIA_SDCARD_SINK_SECTOR_BYTES;
        const size_t batch_size = sector_offset == 0 ? sink->write_batch_bytes :
                                  MEDIA_SDCARD_SINK_SECTOR_BYTES - sector_offset;
        const size_t available = batch_size - sink->staged_bytes;
        const size_t received = xStreamBufferReceive(sink->stream, sink->staging + sink->staged_bytes,
                                                      available, 0);
        if (received != 0) {
            sink->staged_bytes += received;
            sink->file_position += received;
            xSemaphoreGive(sink->producer_ready);
            if (received == available && flush_staging(sink) != ESP_OK) {
                /* FatFs 关闭出错的文件前，先唤醒等待缓冲区空间的生产者。 */
                report_result(sink, ESP_FAIL, false);
                status = close_file(sink, ESP_FAIL);
                break;
            }
            continue;
        }

        if (command == SINK_COMMAND_NONE) {
            xSemaphoreTake(sink->work_ready, portMAX_DELAY);
            continue;
        }
        sink->stats.drain_us += esp_timer_get_time() - sink->command_us;
        if (command == SINK_COMMAND_FINISH) {
            status = finish_file(sink);
            break;
        }

        status = patch_file(sink);
        if (status != ESP_OK) {
            status = close_file(sink, status);
            break;
        }
        report_result(sink, ESP_OK, false);
    }

    /* 发布结果后挂起，由调用方删除任务并回收其存储。 */
    report_result(sink, status, true);
    vTaskSuspend(NULL);
}

static void report_result(media_sdcard_sink_t *sink, esp_err_t status, bool done)
{
    const int result_errno = status == ESP_OK ? 0 : errno;
    taskENTER_CRITICAL(&sink->control_lock);
    sink->result = status;
    sink->result_errno = result_errno;
    if (status == ESP_OK || done) {
        sink->command = SINK_COMMAND_NONE;
    }
    sink->done = done;
    taskEXIT_CRITICAL(&sink->control_lock);
    xSemaphoreGive(sink->producer_ready);
    if (status != ESP_OK) {
        errno = result_errno;
    }
}

static void release_runtime(media_sdcard_sink_t *sink)
{
    if (sink->stream != NULL) {
        vStreamBufferDelete(sink->stream);
    }
    if (sink->work_ready != NULL) {
        vSemaphoreDelete(sink->work_ready);
    }
    if (sink->producer_ready != NULL) {
        vSemaphoreDelete(sink->producer_ready);
    }
    *sink = (media_sdcard_sink_t){ .stats = sink->stats };
}

static esp_err_t patch_file(media_sdcard_sink_t *sink)
{
    /* 先写入剩余暂存数据，避免回写覆盖尚未提交的字节。 */
    if (flush_staging(sink) != ESP_OK || lseek(sink->fd, (off_t)sink->patch_offset, SEEK_SET) < 0) {
        return ESP_FAIL;
    }

    const uint8_t *next = sink->patch_data;
    size_t offset = sink->patch_offset;
    size_t remaining = sink->patch_size;
    while (remaining != 0) {
        const size_t available = MEDIA_SDCARD_SINK_SECTOR_BYTES - offset % MEDIA_SDCARD_SINK_SECTOR_BYTES;
        const size_t copied = remaining < available ? remaining : available;
        memcpy(sink->staging, next, copied);
        sink->staged_bytes = copied;
        if (flush_staging(sink) != ESP_OK) {
            return ESP_FAIL;
        }
        next += copied;
        offset += copied;
        remaining -= copied;
    }
    return lseek(sink->fd, (off_t)sink->file_position, SEEK_SET) < 0 ? ESP_FAIL : ESP_OK;
}

static esp_err_t finish_file(media_sdcard_sink_t *sink)
{
    esp_err_t status = flush_staging(sink);
    if (status == ESP_OK && fsync(sink->fd) != 0) {
        status = ESP_FAIL;
    }
    status = close_file(sink, status);
    if (status != ESP_OK) {
        return status;
    }

    /* FatFs 重命名时会持卷锁再次检查目标名，避免覆盖并发创建的成品文件。 */
    status = check_available_path(sink->completed_path);
    if (status != ESP_OK) {
        return status;
    }
    return rename(sink->temporary_path, sink->completed_path) == 0 ? ESP_OK : ESP_FAIL;
}

static esp_err_t flush_staging(media_sdcard_sink_t *sink)
{
    size_t written = 0;
    while (written < sink->staged_bytes) {
        /* 短写后接着提交剩余字节，遇到 EINTR 则重试同一段。 */
        const ssize_t length = write(sink->fd, sink->staging + written, sink->staged_bytes - written);
        if (length < 0 && errno == EINTR) {
            continue;
        }
        if (length <= 0) {
            if (length == 0) {
                errno = EIO;
            }
            return ESP_FAIL;
        }
        written += (size_t)length;
    }
    sink->staged_bytes = 0;
    return ESP_OK;
}

static esp_err_t close_file(media_sdcard_sink_t *sink, esp_err_t prior_result)
{
    const int saved_errno = errno;
    const int result = close(sink->fd);
    /* ESP-IDF 的 close 调用会移除描述符，文件系统报告关闭失败时也一样。 */
    sink->fd = -1;
    sink->staged_bytes = 0;
    if (prior_result != ESP_OK) {
        errno = saved_errno;
        return prior_result;
    }
    return result == 0 ? ESP_OK : ESP_FAIL;
}
