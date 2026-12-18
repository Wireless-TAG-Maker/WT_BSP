/**
 * @file wt_pipeline_runner.h
 * @author Wireless-Tag
 * @brief Run a pipeline on a caller-backed FreeRTOS task.
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

#ifndef WT_PIPELINE_RUNNER_H
#define WT_PIPELINE_RUNNER_H

/* ==================== [Includes] ========================================== */

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "wt_pipeline.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/**
 * @brief Caller-provided task stack and scheduling priority.
 */
typedef struct {
    /**
     * @brief Caller-owned task stack allocated as a static StackType_t array.
     */
    StackType_t *stack;

    /**
     * @brief Size in bytes of the supplied array, for example sizeof(stack).
     */
    size_t stack_size;

    /**
     * @brief FreeRTOS worker priority, below configMAX_PRIORITIES.
     */
    UBaseType_t priority;
} wt_pipeline_runner_config_t;

/**
 * @brief Internal execution state.
 */
typedef enum {
    WT_PIPELINE_RUNNER_STOPPED,  /**< The nodes can be opened for a new run. */
    WT_PIPELINE_RUNNER_RUNNING,  /**< The worker may step the pipeline. */
    WT_PIPELINE_RUNNER_STOPPING, /**< A stop or deinitialization is pending. */
    WT_PIPELINE_RUNNER_ENDED,    /**< The source ended and the chain drained. */
    WT_PIPELINE_RUNNER_FAILED,   /**< A callback failed and stop may be retried. */
} wt_pipeline_runner_state_t;

/**
 * @brief Internal commands for the worker.
 */
typedef enum {
    WT_PIPELINE_RUNNER_NO_COMMAND, /**< No lifecycle request is pending. */
    WT_PIPELINE_RUNNER_START,      /**< Open nodes. */
    WT_PIPELINE_RUNNER_STOP,       /**< Stop and close nodes. */
    WT_PIPELINE_RUNNER_EXIT,       /**< Deinitialize the core and park the worker. */
} wt_pipeline_runner_command_t;

/**
 * @brief Caller-owned runner. Statically allocate and zero-initialize before use.
 *
 * All fields are private to the implementation. Keep the object, task stack
 * and node storage valid until deinitialization succeeds.
 */
typedef struct {
    wt_pipeline_obj_t pipeline;              /**< Synchronous core, driven by the worker. */
    StaticTask_t task_storage;               /**< Worker task control block. */
    StaticSemaphore_t lock_storage;         /**< Storage for the state mutex. */
    StaticSemaphore_t work_ready_storage;    /**< Storage for the worker signal. */
    StaticSemaphore_t command_done_storage;  /**< Storage for the command acknowledgment. */
    TaskHandle_t task;                       /**< Worker task handle. */
    SemaphoreHandle_t lock;                  /**< Protects execution and command state. */
    SemaphoreHandle_t work_ready;            /**< Signals a pending command to the worker. */
    SemaphoreHandle_t command_done;          /**< Signals command completion to its caller. */
    esp_err_t command_result;                /**< Result of the last control command. */
    wt_pipeline_runner_state_t state;        /**< Execution state. */
    wt_pipeline_runner_command_t command;     /**< Next lifecycle command. */
    bool control_active;                     /**< Whether a control caller owns the reply. */
} wt_pipeline_runner_obj_t;

/* ==================== [Global Prototypes] ================================= */

/**
 * @brief Initialize the pipeline and create its static worker task.
 *
 * Node callbacks run on the worker. They may use bounded blocking operations
 * and must not call this runner's APIs.
 *
 * @param[in,out] runner Initially zeroed runner storage.
 * @param[in] pipeline Source, processors and sink, with the same lifetime
 *                     requirements as wt_pipeline_init().
 * @param[in] config Task setup. Keep the task stack valid until deinitialization.
 * @retval ESP_OK The worker is ready, with the pipeline stopped.
 * @retval ESP_ERR_INVALID_ARG An argument or pipeline descriptor is invalid.
 * @retval ESP_ERR_INVALID_STATE The runner is already initialized.
 * @retval ESP_ERR_NO_MEM A static synchronization object or task could not be created.
 */
esp_err_t wt_pipeline_runner_init(wt_pipeline_runner_obj_t *runner,
                                 const wt_pipeline_config_t *pipeline,
                                 const wt_pipeline_runner_config_t *config);

/**
 * @brief Open nodes on the worker and start stepping the pipeline.
 *
 * A step failure is logged by the worker, which then waits for stop or
 * deinitialization so the application can clean up or restart.
 *
 * @param[in,out] runner Initialized runner. Serialize lifecycle calls.
 * @retval ESP_OK The runner is running.
 * @retval ESP_ERR_INVALID_ARG The runner is NULL.
 * @retval ESP_ERR_INVALID_STATE The runner is uninitialized, has a command
 *                               pending, has an active or ended run, requires
 *                               cleanup, or the caller is the worker.
 * @return Otherwise, the node open error. Call stop before retrying.
 */
esp_err_t wt_pipeline_runner_start(wt_pipeline_runner_obj_t *runner);

/**
 * @brief Stop stepping and wait for in-flight work, then close any nodes.
 *
 * @param[in,out] runner Initialized runner. Serialize lifecycle calls.
 * @retval ESP_OK The pipeline is stopped.
 * @retval ESP_ERR_INVALID_ARG The runner is NULL.
 * @retval ESP_ERR_INVALID_STATE The runner is uninitialized, has a command pending,
 *                               or the caller is the worker.
 * @return Otherwise, the cleanup error. Call stop again to retry.
 */
esp_err_t wt_pipeline_runner_stop(wt_pipeline_runner_obj_t *runner);

/**
 * @brief Stop and deinitialize the core, then delete the parked worker.
 *
 * Ensure no other tasks are calling or about to call the runner.
 *
 * @param[in,out] runner Runner storage, zeroed again only on success.
 * @retval ESP_OK Cleanup completed, or the runner was zero-initialized.
 * @retval ESP_ERR_INVALID_ARG The runner is NULL.
 * @retval ESP_ERR_INVALID_STATE A control command is pending or the caller is the worker.
 * @return Otherwise, the cleanup error. The runner remains valid for a retry.
 */
esp_err_t wt_pipeline_runner_deinit(wt_pipeline_runner_obj_t *runner);

/* ==================== [Macros] ============================================ */

#ifdef __cplusplus
}
#endif

#endif // WT_PIPELINE_RUNNER_H
