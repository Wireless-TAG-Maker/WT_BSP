/**
 * @file wt_pipeline_runner.c
 * @author Wireless-Tag
 * @brief Schedule a node pipeline on a caller-backed FreeRTOS task.
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

/* ==================== [Includes] ========================================== */

#include "wt_pipeline_runner.h"

#include <stdint.h>

#include "esp_log.h"

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/* ==================== [Static Prototypes] ================================= */

static void destroy_sync(wt_pipeline_runner_obj_t *runner);
static esp_err_t send_command(wt_pipeline_runner_obj_t *runner, wt_pipeline_runner_command_t command);
static void worker_task(void *context);
static void run_command(wt_pipeline_runner_obj_t *runner, wt_pipeline_runner_command_t command);
static void run_step(wt_pipeline_runner_obj_t *runner);

/* ==================== [Static Variables] ================================== */

static const char *TAG = "wt_pipeline_runner";

/* ==================== [Macros] ============================================ */

/* ==================== [Global Functions] ================================== */

esp_err_t wt_pipeline_runner_init(wt_pipeline_runner_obj_t *runner,
                                 const wt_pipeline_config_t *pipeline,
                                 const wt_pipeline_runner_config_t *config)
{
    if (runner == NULL || config == NULL || config->stack == NULL ||
            config->stack_size < configMINIMAL_STACK_SIZE || config->stack_size > UINT32_MAX ||
            config->priority >= configMAX_PRIORITIES) {
        return ESP_ERR_INVALID_ARG;
    }
    if (runner->task != NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    esp_err_t err = wt_pipeline_init(&runner->pipeline, pipeline);
    if (err != ESP_OK) {
        return err;
    }

    runner->lock = xSemaphoreCreateMutexStatic(&runner->lock_storage);
    runner->work_ready = xSemaphoreCreateBinaryStatic(&runner->work_ready_storage);
    runner->command_done = xSemaphoreCreateBinaryStatic(&runner->command_done_storage);
    if (runner->lock != NULL && runner->work_ready != NULL && runner->command_done != NULL) {
        runner->task = xTaskCreateStatic(worker_task, "wt_pipeline", (uint32_t)config->stack_size,
                                         runner, config->priority, config->stack, &runner->task_storage);
        if (runner->task != NULL) {
            return ESP_OK;
        }
    }

    /* No nodes have been opened and no worker survived a failed initialization. */
    wt_pipeline_deinit(&runner->pipeline);
    destroy_sync(runner);
    return ESP_ERR_NO_MEM;
}

esp_err_t wt_pipeline_runner_start(wt_pipeline_runner_obj_t *runner)
{
    return send_command(runner, WT_PIPELINE_RUNNER_START);
}

esp_err_t wt_pipeline_runner_stop(wt_pipeline_runner_obj_t *runner)
{
    return send_command(runner, WT_PIPELINE_RUNNER_STOP);
}

esp_err_t wt_pipeline_runner_deinit(wt_pipeline_runner_obj_t *runner)
{
    if (runner == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (runner->task == NULL) {
        return ESP_OK;
    }
    esp_err_t err = send_command(runner, WT_PIPELINE_RUNNER_EXIT);
    if (err != ESP_OK) {
        return err;
    }

    /* Acknowledgment can wake this caller before the worker leaves the other core. */
    while (eTaskGetState(runner->task) != eSuspended) {
        vTaskDelay(1);
    }
    vTaskDelete(runner->task);
    destroy_sync(runner);
    return ESP_OK;
}

/* ==================== [Static Functions] ================================== */

static void destroy_sync(wt_pipeline_runner_obj_t *runner)
{
    if (runner->command_done != NULL) {
        vSemaphoreDelete(runner->command_done);
    }
    if (runner->work_ready != NULL) {
        vSemaphoreDelete(runner->work_ready);
    }
    if (runner->lock != NULL) {
        vSemaphoreDelete(runner->lock);
    }
    *runner = (wt_pipeline_runner_obj_t){0};
}

static esp_err_t send_command(wt_pipeline_runner_obj_t *runner, wt_pipeline_runner_command_t command)
{
    if (runner == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (runner->task == NULL || xTaskGetCurrentTaskHandle() == runner->task) {
        return ESP_ERR_INVALID_STATE;
    }

    xSemaphoreTake(runner->lock, portMAX_DELAY);
    if (runner->control_active ||
            (command == WT_PIPELINE_RUNNER_START && runner->state != WT_PIPELINE_RUNNER_STOPPED)) {
        xSemaphoreGive(runner->lock);
        return ESP_ERR_INVALID_STATE;
    }
    runner->control_active = true;
    runner->command = command;
    if (command != WT_PIPELINE_RUNNER_START) {
        runner->state = WT_PIPELINE_RUNNER_STOPPING;
    }
    xSemaphoreGive(runner->work_ready);
    xSemaphoreGive(runner->lock);

    xSemaphoreTake(runner->command_done, portMAX_DELAY);
    xSemaphoreTake(runner->lock, portMAX_DELAY);
    esp_err_t err = runner->command_result;
    runner->control_active = false;
    xSemaphoreGive(runner->lock);
    return err;
}

static void worker_task(void *context)
{
    wt_pipeline_runner_obj_t *runner = context;
    for (;;) {
        xSemaphoreTake(runner->lock, portMAX_DELAY);
        const wt_pipeline_runner_command_t command = runner->command;
        runner->command = WT_PIPELINE_RUNNER_NO_COMMAND;
        const bool can_step = runner->state == WT_PIPELINE_RUNNER_RUNNING;
        xSemaphoreGive(runner->lock);

        if (command != WT_PIPELINE_RUNNER_NO_COMMAND) {
            run_command(runner, command);
        } else if (can_step) {
            run_step(runner);
        } else {
            /* Leave task notification slots available to drivers used by nodes. */
            xSemaphoreTake(runner->work_ready, portMAX_DELAY);
        }
    }
}

static void run_command(wt_pipeline_runner_obj_t *runner, wt_pipeline_runner_command_t command)
{
    esp_err_t err;
    switch (command) {
    case WT_PIPELINE_RUNNER_START:
        err = wt_pipeline_start(&runner->pipeline);
        break;
    case WT_PIPELINE_RUNNER_STOP:
        err = wt_pipeline_stop(&runner->pipeline);
        break;
    default: /* WT_PIPELINE_RUNNER_EXIT */
        err = wt_pipeline_deinit(&runner->pipeline);
        break;
    }

    xSemaphoreTake(runner->lock, portMAX_DELAY);
    runner->command_result = err;
    if (err == ESP_OK) {
        runner->state = command == WT_PIPELINE_RUNNER_START ?
                        WT_PIPELINE_RUNNER_RUNNING : WT_PIPELINE_RUNNER_STOPPED;
    } else {
        runner->state = WT_PIPELINE_RUNNER_FAILED;
    }
    xSemaphoreGive(runner->lock);
    xSemaphoreGive(runner->command_done);

    if (command == WT_PIPELINE_RUNNER_EXIT && err == ESP_OK) {
        /* Only the owner deletes this fully suspended task and reuses its storage. */
        vTaskSuspend(NULL);
    }
}

static void run_step(wt_pipeline_runner_obj_t *runner)
{
    /* Node callbacks can block, so run a step outside the lifecycle lock. */
    wt_pipeline_step_result_t result;
    esp_err_t err = wt_pipeline_step(&runner->pipeline, &result);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Pipeline step failed: %s", esp_err_to_name(err));
    }

    if (err != ESP_OK || result == WT_PIPELINE_STEP_END) {
        xSemaphoreTake(runner->lock, portMAX_DELAY);
        if (runner->state == WT_PIPELINE_RUNNER_RUNNING) {
            runner->state = err == ESP_OK ? WT_PIPELINE_RUNNER_ENDED : WT_PIPELINE_RUNNER_FAILED;
        }
        xSemaphoreGive(runner->lock);
    } else if (result == WT_PIPELINE_STEP_IDLE) {
        /* Idle sources may return immediately. Retry at most once per tick. */
        xSemaphoreTake(runner->work_ready, 1);
    }
}
