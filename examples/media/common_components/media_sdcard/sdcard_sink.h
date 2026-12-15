/**
 * @file sdcard_sink.h
 * @author Wireless-Tag
 * @brief 使用调用方提供的缓冲区，将字节数据写入已挂载的 SD 卡。
 * @version 0.1
 * @date 2026-11-27
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

#ifndef WT_MEDIA_SDCARD_SINK_H
#define WT_MEDIA_SDCARD_SINK_H

/* ==================== [Includes] ========================================== */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"
#include "wt_pipeline.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== [Defines] =========================================== */

/**
 * @brief SD 扇区大小，单位为字节。
 */
#define MEDIA_SDCARD_SINK_SECTOR_BYTES 512U

/* ==================== [Typedefs] ========================================== */

/**
 * @brief 异步写卡节点所需的缓冲区和任务设置，由调用方提供。
 */
typedef struct {
    /**
     * @brief 合并写入的内部 DMA 暂存缓冲区，须满足 DMA 的对齐要求。
     */
    uint8_t *staging;
    /**
     * @brief 暂存缓冲区容量，单位为字节，至少为 MEDIA_SDCARD_SINK_SECTOR_BYTES。
     */
    size_t staging_capacity;
    /**
     * @brief 字节流缓冲区的静态存储，与 DMA 暂存缓冲区各自独立。
     */
    uint8_t *stream_storage;
    /**
     * @brief 字节流缓冲区的总容量，单位为字节，须大于 sizeof(configMESSAGE_BUFFER_LENGTH_TYPE)。
     *
     * FreeRTOS 预留 1 字节区分缓冲区为空或为满，可用容量相应减 1 字节。
     */
    size_t stream_storage_size;
    /**
     * @brief FreeRTOS 写卡任务的静态栈，位于内部内存。
     */
    StackType_t *task_stack;
    /**
     * @brief 任务栈大小，单位为字节，至少为 configMINIMAL_STACK_SIZE。
     */
    size_t task_stack_size;
    /**
     * @brief 写卡任务的 FreeRTOS 优先级，须小于 configMAX_PRIORITIES。
     */
    UBaseType_t task_priority;
    /**
     * @brief 为 true 时，将写卡任务绑定到 task_core_id 指定的核。
     */
    bool pin_task;
    /**
     * @brief pin_task 为 true 时指定写卡任务的核编号，范围为 0 到 configNUMBER_OF_CORES - 1。
     */
    BaseType_t task_core_id;
    /**
     * @brief 对齐整扇区时的合并写入大小，单位为字节。设为 0 时沿用单扇区写入。
     *
     * 非零值须为扇区大小的整数倍，且不得超过 staging_capacity。
     */
    size_t write_batch_bytes;
} media_sdcard_sink_config_t;

/**
 * @brief 当前或最近一次关闭的录像文件的统计数据。
 */
typedef struct {
    /**
     * @brief 追加写入已接收的总字节数，包含仍在缓冲区中的字节。
     */
    size_t bytes_written;
    /**
     * @brief 生产者每次送入数据后观测到的缓冲区占用峰值，单位为字节。
     */
    size_t peak_buffered_bytes;
    /**
     * @brief 生产者等待缓冲区空间的累计耗时，单位为微秒。
     */
    int64_t producer_wait_us;
    /**
     * @brief 从提交回写或完成命令到排空字节流缓冲区的累计耗时，单位为微秒。
     *
     * 包含任务调度和写入先前排队数据的时间。回写、最后一次扇区写入、
     * 同步和关闭文件的时间另计。
     */
    int64_t drain_us;
} media_sdcard_sink_stats_t;

/**
 * @brief 由调用方持有的文件和任务状态，供单个生产者使用。
 *
 * 首次使用前将对象清零，后续由组件维护各字段。
 * 生产者须串行调用追加写入和生命周期接口。
 */
typedef struct {
    /**
     * @brief 写卡任务退出后保留的统计数据。
     */
    media_sdcard_sink_stats_t stats;
    /**
     * @brief 文件打开期间借用的临时文件路径。
     */
    const char *temporary_path;
    /**
     * @brief 文件打开期间借用的成品文件路径。
     */
    const char *completed_path;
    /**
     * @brief 写卡任务借用的 DMA 暂存缓冲区，由调用方持有。
     */
    uint8_t *staging;
    /**
     * @brief 对齐整扇区时的合并写入大小，单位为字节。
     */
    size_t write_batch_bytes;
    /**
     * @brief 从调用方借用的字节流缓冲区存储。
     */
    uint8_t *stream_storage;
    /**
     * @brief 字节流缓冲区的总容量，单位为字节。
     */
    size_t stream_storage_size;
    /**
     * @brief 暂存缓冲区中等待写入的字节数。
     */
    size_t staged_bytes;
    /**
     * @brief 追加位置的字节偏移，包含写卡任务已暂存的数据。
     */
    size_t file_position;
    /**
     * @brief 写卡任务启动后由其持有的 POSIX 文件描述符。
     */
    int fd;
    /**
     * @brief 字节流缓冲区的静态内核对象。
     */
    StaticStreamBuffer_t stream_state;
    /**
     * @brief 写卡任务的静态内核对象。
     */
    StaticTask_t task_state;
    /**
     * @brief 通知有新数据或命令的静态信号量对象。
     */
    StaticSemaphore_t work_ready_state;
    /**
     * @brief 向生产者通知空间变化或执行结果的静态信号量对象。
     */
    StaticSemaphore_t producer_ready_state;
    /**
     * @brief 字节流缓冲区句柄，有效期至写卡任务挂起。
     */
    StreamBufferHandle_t stream;
    /**
     * @brief 写卡任务的句柄，关闭后为 NULL。
     */
    TaskHandle_t task;
    /**
     * @brief 通知写卡任务有新数据或命令。
     */
    SemaphoreHandle_t work_ready;
    /**
     * @brief 通知生产者缓冲区已腾出空间、命令已完成或发生错误。
     */
    SemaphoreHandle_t producer_ready;
    /**
     * @brief 保护任务之间交接的命令和执行结果。
     */
    portMUX_TYPE control_lock;
    /**
     * @brief 待执行的命令，无命令时为 0。
     */
    unsigned command;
    /**
     * @brief 生产者提交待执行命令的时间，单位为微秒。
     */
    int64_t command_us;
    /**
     * @brief 待执行回写命令借用的数据，由调用方持有。
     */
    const void *patch_data;
    /**
     * @brief 回写的起始偏移，单位为字节。
     */
    size_t patch_offset;
    /**
     * @brief 回写长度，单位为字节。
     */
    size_t patch_size;
    /**
     * @brief 当前命令的结果，或导致写卡任务退出的错误。
     */
    esp_err_t result;
    /**
     * @brief 写卡操作失败时保存的 errno。
     */
    int result_errno;
    /**
     * @brief 写卡任务是否已关闭文件并即将挂起。
     */
    bool done;
} media_sdcard_sink_t;

/* ==================== [Global Prototypes] ================================= */

/**
 * @brief 独占创建临时文件，并启动静态分配的写卡任务。
 *
 * 调用前须挂载 FAT 卷。配置对象只在本次调用期间借用。两个路径及配置中指定的存储区
 * 须保持有效，直到 media_sdcard_sink_finish() 或 media_sdcard_sink_abort() 返回。
 * @param[in,out] sink 由调用方持有且已清零或已关闭的写卡对象。
 * @param[in] temporary_path 临时文件路径，须使用尚未占用的名称。
 * @param[in] completed_path 同一 FAT 卷上的成品文件路径，须与临时路径不同。
 * @param[in] config 调用方提供的缓冲区和写卡任务设置，各存储区须互不重叠。
 * @retval ESP_OK 写卡任务已接管新建文件，并借用路径和存储区。
 * @retval ESP_ERR_INVALID_ARG 必需参数无效。
 * @retval ESP_ERR_INVALID_STATE 写卡节点已经打开。
 * @retval ESP_ERR_NO_MEM 静态内核对象或任务初始化失败。
 * @retval ESP_FAIL 查询或创建文件失败。查看 errno，任一路径已存在均可返回 EEXIST。
 */
esp_err_t media_sdcard_sink_open(media_sdcard_sink_t *sink, const char *temporary_path,
                                 const char *completed_path, const media_sdcard_sink_config_t *config);

/**
 * @brief 将字节复制到字节流缓冲区，供写卡任务合并为整扇区写入。
 *
 * 缓冲区满时，等待写卡任务腾出空间或报告错误。发生 I/O 错误时，临时文件可能已经
 * 写入部分数据。此时通过 media_sdcard_sink_abort() 或 media_sdcard_sink_finish()
 * 清理状态，以免重发导致重复写入。
 * @param[in,out] sink 本次调用期间借用的已打开写卡对象。
 * @param[in] data 本次调用期间借用的数据，须与节点缓冲区各自独立。size 为 0 时可传 NULL。
 * @param[in] size 追加字节数，最大为有符号 32 位文件长度上限减去已接收的长度。
 * @retval ESP_OK 全部字节已复制，写卡任务可继续处理缓冲区中的数据。
 * @retval ESP_ERR_INVALID_ARG 必需参数无效，或数据与节点缓冲区重叠。
 * @retval ESP_ERR_INVALID_STATE 写卡节点已关闭。
 * @retval ESP_ERR_INVALID_SIZE 追加后的文件长度将超过 INT32_MAX 字节。
 * @retval ESP_FAIL 写入失败，调用方的 errno 会设置为写卡任务记录的错误。
 */
esp_err_t media_sdcard_sink_write(media_sdcard_sink_t *sink, const void *data, size_t size);

/**
 * @brief 回写已有的字节范围，并将文件位置恢复到追加位置。
 *
 * 回写前，写卡任务先排空字节流缓冲区并写入此前接收的数据。
 * 回写范围须落在已接收的数据长度内。
 * @param[in,out] sink 本次调用期间借用的已打开写卡对象。
 * @param[in] offset 相对于文件起始位置的字节偏移。
 * @param[in] data 本次调用期间借用的回写数据，须与节点缓冲区各自独立。
 * @param[in] size 回写字节数，为 0 时跳过回写。
 * @retval ESP_OK 回写完成，可从原位置继续追加。
 * @retval ESP_ERR_INVALID_ARG 必需参数无效，或数据与节点缓冲区重叠。
 * @retval ESP_ERR_INVALID_STATE 写卡节点已关闭。
 * @retval ESP_ERR_INVALID_SIZE 回写范围超出已接收的数据长度。
 * @retval ESP_FAIL 写入或定位失败。查看 errno 并关闭未完成的文件。
 */
esp_err_t media_sdcard_sink_write_at(media_sdcard_sink_t *sink, size_t offset, const void *data, size_t size);

/**
 * @brief 生成在回调返回前复制输入字节数据的管线接收节点。
 * @param[in,out] sink 已打开的写卡对象，由管线借用至停止使用该节点。
 * @return 接收节点描述。@p sink 为 NULL 时返回空描述。
 */
wt_pipeline_sink_t media_sdcard_sink_node(media_sdcard_sink_t *sink);

/**
 * @brief 排空缓冲区、同步并关闭文件，再将临时文件改为成品名称。
 *
 * 调用前停止使用该节点的管线。成品名称已存在时，FAT 卷会拒绝重命名。
 * 返回时，写卡任务已停止，调用方可以重新使用路径和存储区。
 * 发生 I/O 错误时保留临时文件，便于排查。
 * @param[in,out] sink 已打开且已停止接收新数据的写卡对象。
 * @retval ESP_OK 成品文件已保存到最终路径。
 * @retval ESP_ERR_INVALID_ARG sink 为 NULL。
 * @retval ESP_ERR_INVALID_STATE 写卡节点已关闭。
 * @retval ESP_FAIL 本次操作或此前写入失败。查看 errno。
 */
esp_err_t media_sdcard_sink_finish(media_sdcard_sink_t *sink);

/**
 * @brief 丢弃待写入数据并关闭节点，同时保留临时文件。
 *
 * 调用前停止使用该节点的管线。返回时，写卡任务已停止，
 * 调用方可以重新使用路径和存储区。
 * @param[in,out] sink 由调用方持有的已打开或已关闭的写卡对象。
 * @retval ESP_OK 文件已关闭，也适用于重复关闭。
 * @retval ESP_ERR_INVALID_ARG sink 为 NULL。
 * @retval ESP_FAIL 写卡或关闭操作失败。查看 errno。
 */
esp_err_t media_sdcard_sink_abort(media_sdcard_sink_t *sink);

/**
 * @brief 在完成或中止操作等待写卡任务退出后读取统计数据。
 * @param[in] sink 本次操作结束后已关闭的写卡对象。
 * @return 写卡统计。@p sink 为 NULL 或写卡任务尚未退出时返回全零统计。
 */
media_sdcard_sink_stats_t media_sdcard_sink_get_stats(const media_sdcard_sink_t *sink);

/* ==================== [Macros] ============================================ */

#ifdef __cplusplus
}
#endif

#endif /* WT_MEDIA_SDCARD_SINK_H */
