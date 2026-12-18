/**
 * @file wt_pipeline.h
 * @author Wireless-Tag
 * @brief Synchronous pipeline for borrowed data.
 * @version 0.1
 *
 * @copyright Copyright (c) 2026, Wireless-Tag. All rights reserved.
 */

#ifndef WT_PIPELINE_H
#define WT_PIPELINE_H

/* ==================== [Includes] ========================================== */

#include <stdbool.h>
#include <stddef.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== [Defines] =========================================== */

/* ==================== [Typedefs] ========================================== */

/**
 * @brief A read-only view of bytes owned by a node or by the caller.
 *
 * A populated view contains a non-NULL pointer and a positive size.
 * An empty view is represented by {NULL, 0}.
 */
typedef struct {
    /**
     * @brief Start of the borrowed data.
     */
    const void *data;

    /**
     * @brief Number of accessible bytes.
     */
    size_t size;
} wt_pipeline_data_t;

/**
 * @brief Result returned by a successful source read.
 */
typedef enum {
    /**
     * @brief One populated view is available for processing.
     */
    WT_PIPELINE_INPUT_DATA,

    /**
     * @brief No input is currently available. Return an empty view.
     */
    WT_PIPELINE_INPUT_IDLE,

    /**
     * @brief The source reached end of stream. Return an empty view.
     */
    WT_PIPELINE_INPUT_END,
} wt_pipeline_input_result_t;

/**
 * @brief Result of a successful pipeline step.
 */
typedef enum {
    /**
     * @brief The sink consumed one view.
     */
    WT_PIPELINE_STEP_OUTPUT,

    /**
     * @brief A processor dropped the input. The sink was skipped.
     */
    WT_PIPELINE_STEP_DROPPED,

    /**
     * @brief The source is idle. A later step can try again.
     */
    WT_PIPELINE_STEP_IDLE,

    /**
     * @brief The source ended and all streaming processors are drained.
     *        This result persists until stop.
     */
    WT_PIPELINE_STEP_END,

    /**
     * @brief A streaming processor accepted input or the pipeline advanced its
     *        end-of-stream handling. Call step again to continue.
     */
    WT_PIPELINE_STEP_PROGRESS,
} wt_pipeline_step_result_t;

/**
 * @brief Common lifecycle callbacks of one node.
 *
 * Callbacks run in the caller's context. The caller owns the context and
 * keeps it valid until the pipeline is deinitialized.
 */
typedef struct {
    /**
     * @brief User data supplied to all callbacks of this node. May be NULL.
     */
    void *context;

    /**
     * @brief Prepare the node for a run. Optional.
     *
     * @param[in,out] context Node context.
     * @return ESP_OK on success or a callback error. On failure the callback
     *         must undo its own partial work. This node will not be closed.
     */
    esp_err_t (*open)(void *context);

    /**
     * @brief Release resources for this run. Optional.
     *
     * A node with no open callback is active from the point it is reached
     * during start, so its close callback still runs.
     *
     * @param[in,out] context Node context.
     * @return ESP_OK on success or a callback error. On failure, preserve
     *         enough state for this close to be retried.
     */
    esp_err_t (*close)(void *context);
} wt_pipeline_node_t;

/**
 * @brief Source of at most one borrowed view per step.
 */
typedef struct {
    /**
     * @brief Source context and lifecycle callbacks.
     */
    wt_pipeline_node_t node;

    /**
     * @brief Read from the source. Required.
     *
     * @param[in,out] context Source context.
     * @param[out] output Initially empty. Set it to a populated view for DATA.
     *             The source keeps that view valid until release succeeds,
     *             or until the step returns when release is omitted.
     * @param[out] result Set to DATA, IDLE, or END on success.
     * @return ESP_OK on success or a callback error. Only a successful DATA
     *         result transfers a borrow. Otherwise the source retains
     *         responsibility for any resources acquired by the read.
     */
    esp_err_t (*next)(void *context, wt_pipeline_data_t *output, wt_pipeline_input_result_t *result);

    /**
     * @brief Return a view produced by a successful DATA read. Optional.
     *
     * Omit only when the source view needs no explicit release.
     * A successful DATA read calls release even if the view is malformed.
     *
     * @param[in,out] context Source context.
     * @param[in] input Original source view, also supplied on a retry.
     * @return ESP_OK on success or a callback error. On failure, preserve any
     *         outstanding borrow and the state needed to retry its release.
     */
    esp_err_t (*release)(void *context, const wt_pipeline_data_t *input);
} wt_pipeline_source_t;

/**
 * @brief Result returned by a successful streaming pull.
 */
typedef enum {
    /**
     * @brief One populated output view is ready for downstream processing.
     */
    WT_PIPELINE_STREAM_OUTPUT,

    /**
     * @brief The processor can accept another complete input view immediately.
     *        Return an empty view. This result is valid before finish.
     */
    WT_PIPELINE_STREAM_NEED_INPUT,

    /**
     * @brief The processor has emitted all output after finish.
     *        Return an empty view.
     */
    WT_PIPELINE_STREAM_DRAINED,
} wt_pipeline_stream_result_t;

/**
 * @brief Operations for a processor that consumes and produces at different rates.
 *
 * Use these operations for data that spans input blocks, such as MP3 or AAC
 * read in arbitrary byte chunks, or a parser that emits several records from
 * one input. Keep unfinished data and pending outputs in caller-owned storage.
 * Clear buffered state between runs using the node's lifecycle callbacks.
 */
typedef struct {
    /**
     * @brief Accept one complete input view. Required.
     *
     * Called after pull reports NEED_INPUT. On success consume or copy the
     * complete view, leaving any available outputs for pull. If the view
     * cannot be accepted, return an error to stop processing.
     *
     * @param[in,out] context Processor context.
     * @param[in] input Borrowed read-only view, valid only during the call.
     * @return ESP_OK if the entire input was accepted, or a callback error.
     */
    esp_err_t (*push)(void *context, const wt_pipeline_data_t *input);

    /**
     * @brief Produce one pending output or report the processor state. Required.
     *
     * May be called before the first push and again after returning NEED_INPUT.
     * After running out of pending outputs, report NEED_INPUT before finish
     * or DRAINED afterwards. The pipeline pulls until the processor reports
     * one of these results before sending more input or finishing downstream.
     *
     * @param[in,out] context Processor context.
     * @param[out] output Initially empty. Set to a populated view for OUTPUT.
     *             Keep its bytes readable through the end of the current step.
     * @param[out] result Set to OUTPUT, NEED_INPUT, or DRAINED on success.
     * @return ESP_OK on success or a callback error.
     */
    esp_err_t (*pull)(void *context, wt_pipeline_data_t *output, wt_pipeline_stream_result_t *result);

    /**
     * @brief Signal end of input and prepare any remaining outputs. Required.
     *
     * Called once per run after the upstream is exhausted. Any remaining
     * data is retrieved by pull. Stop may close the node before finish or
     * before all output has been pulled.
     *
     * @param[in,out] context Processor context.
     * @return ESP_OK on success or a callback error.
     */
    esp_err_t (*finish)(void *context);
} wt_pipeline_stream_ops_t;

/**
 * @brief Synchronous processing node configured with either process or stream.
 *
 * Media format and other application-specific information can be shared
 * through node contexts. For formats learned at runtime, an upstream node
 * can update the shared context before publishing the first output so the
 * receiving node can configure itself when it receives data. For format changes,
 * drain old data before updating shared state or associate the format with
 * each output in the application's data.
 */
typedef struct {
    /**
     * @brief Processor context and lifecycle callbacks.
     */
    wt_pipeline_node_t node;

    /**
     * @brief Pass through, transform, or drop one input.
     *
     * Use for independently processed blocks such as complete CSI frames
     * or fixed-format PCM blocks with gain applied. Set stream to NULL.
     *
     * @param[in,out] context Processor context.
     * @param[in] input Borrowed read-only view, valid for the call.
     * @param[out] output Initially empty. Copy the input view for passthrough,
     *             publish a view backed by caller-owned storage for a transform,
     *             or leave the view empty to drop. Published bytes must remain
     *             readable through the rest of the step.
     * @return ESP_OK on success or a callback error. The pipeline ignores the
     *         output on error.
     */
    esp_err_t (*process)(void *context, const wt_pipeline_data_t *input, wt_pipeline_data_t *output);

    /**
     * @brief Borrowed operation table for a streaming processor. Set process
     *        to NULL when this is used. Keep the table valid and unchanged
     *        until wt_pipeline_deinit() succeeds.
     */
    const wt_pipeline_stream_ops_t *stream;
} wt_pipeline_processor_t;

/**
 * @brief Synchronous consumer at the end of the pipeline.
 */
typedef struct {
    /**
     * @brief Sink context and lifecycle callbacks.
     */
    wt_pipeline_node_t node;

    /**
     * @brief Consume one borrowed view. Required.
     *
     * @param[in,out] context Sink context.
     * @param[in] input Read-only view. Finish reading it before returning.
     * @return ESP_OK on success or a callback error.
     */
    esp_err_t (*consume)(void *context, const wt_pipeline_data_t *input);
} wt_pipeline_sink_t;

/**
 * @brief A source, an ordered processor array, and a sink.
 */
typedef struct {
    /**
     * @brief Source descriptor copied by wt_pipeline_init().
     */
    wt_pipeline_source_t source;

    /**
     * @brief Borrowed processor array in processing order. Keep it unchanged
     *        and valid until wt_pipeline_deinit() succeeds. May be NULL when
     *        processor_count is zero.
     */
    const wt_pipeline_processor_t *processors;

    /**
     * @brief Number of entries in processors. Zero connects source to sink.
     */
    size_t processor_count;

    /**
     * @brief Sink descriptor copied by wt_pipeline_init().
     */
    wt_pipeline_sink_t sink;
} wt_pipeline_config_t;

/**
 * @brief Internal lifecycle state stored in the pipeline object.
 */
typedef enum {
    /**
     * @brief Initial state of zeroed storage.
     */
    WT_PIPELINE_STATE_UNINITIALIZED,

    /**
     * @brief Configured with no open nodes.
     */
    WT_PIPELINE_STATE_READY,

    /**
     * @brief Opening nodes or rolling back a failed start.
     */
    WT_PIPELINE_STATE_STARTING,

    /**
     * @brief Open and ready for a step.
     */
    WT_PIPELINE_STATE_RUNNING,

    /**
     * @brief Processing or releasing a source view.
     */
    WT_PIPELINE_STATE_STEPPING,

    /**
     * @brief Open with end of stream reached.
     */
    WT_PIPELINE_STATE_ENDED,

    /**
     * @brief Cleanup is required before another run.
     */
    WT_PIPELINE_STATE_STOP_REQUIRED,

    /**
     * @brief Releasing a pending view or closing nodes.
     */
    WT_PIPELINE_STATE_STOPPING,
} wt_pipeline_state_t;

/**
 * @brief Static storage for one pipeline.
 *
 * Zero-initialize before first use. The library manages these fields through
 * successful deinitialization. The caller owns this storage and keeps its
 * address stable while initialized.
 */
typedef struct wt_pipeline_obj_t {
    /**
     * @brief Copied configuration with a borrowed processor array.
     */
    wt_pipeline_config_t config;

    /**
     * @brief Current lifecycle state.
     */
    wt_pipeline_state_t state;

    /**
     * @brief Length of the open prefix in source-to-sink order.
     */
    size_t open_count;

    /**
     * @brief Original source view awaiting a successful release.
     */
    wt_pipeline_data_t pending_input;

    /**
     * @brief Whether the source has an outstanding borrow requiring release.
     */
    bool input_pending;

    /**
     * @brief Index of the first streaming processor, or processor_count if none.
     */
    size_t first_stream;

    /**
     * @brief Index of the processor being drained, or processor_count while
     *        processing input or after the last processor is drained.
     */
    size_t drain_index;

    /**
     * @brief Whether finish has succeeded for the current drain index.
     */
    bool drain_started;
} wt_pipeline_obj_t;

/**
 * @brief Handle to a caller-owned, initially zeroed wt_pipeline_obj_t.
 *
 * Serialize calls on the same handle. Callbacks must not reenter the
 * pipeline with that handle.
 */
typedef wt_pipeline_obj_t *wt_pipeline_t;

/* ==================== [Global Prototypes] ================================= */

/**
 * @brief Initialize a caller-owned pipeline object without opening nodes.
 *
 * @param[in,out] pipeline Address of a zero-initialized wt_pipeline_obj_t.
 * @param[in] config Node descriptors and borrowed processor array.
 * @retval ESP_OK Pipeline is ready to start.
 * @retval ESP_ERR_INVALID_ARG NULL argument or invalid node configuration.
 * @retval ESP_ERR_INVALID_STATE The object is already initialized.
 */
esp_err_t wt_pipeline_init(wt_pipeline_t pipeline, const wt_pipeline_config_t *config);

/**
 * @brief Open the source, processors in order, then the sink.
 *
 * If open fails, already opened nodes are closed in reverse order. If that
 * rollback fails, call wt_pipeline_stop() to resume cleanup before starting.
 *
 * @param[in,out] pipeline Initialized pipeline in the stopped state.
 * @retval ESP_OK All nodes are open.
 * @retval ESP_ERR_INVALID_ARG The handle is NULL.
 * @retval ESP_ERR_INVALID_STATE The pipeline is not ready to start.
 * @return On open failure, the error from the failed open callback.
 */
esp_err_t wt_pipeline_start(wt_pipeline_t pipeline);

/**
 * @brief Advance the pipeline, delivering at most one view to the sink.
 *
 * Pending streaming output is processed before reading from the source.
 * After the source ends, continue stepping to drain streaming processors in
 * order. END is sticky until the pipeline is stopped.
 *
 * Callback errors and malformed responses require a stop before further
 * processing. A source release error takes precedence over any processing
 * or sink error from that step. The sink may already have consumed the view
 * before release fails.
 *
 * @param[in,out] pipeline Started pipeline.
 * @param[out] result Step result. Written only on success.
 * @retval ESP_OK A step result is available.
 * @retval ESP_ERR_INVALID_ARG The handle or result pointer is NULL.
 * @retval ESP_ERR_INVALID_STATE The pipeline cannot step in its current state.
 * @retval ESP_ERR_INVALID_RESPONSE A node returned an invalid view or result.
 * @return Any callback error from the step, subject to release precedence.
 */
esp_err_t wt_pipeline_step(wt_pipeline_t pipeline, wt_pipeline_step_result_t *result);

/**
 * @brief Release any outstanding source view, then close nodes in reverse order.
 *
 * A failed release or close can be retried by calling this function again.
 * Nodes already closed successfully stay closed. A stopped or zero-initialized
 * object requires no cleanup. To deliver all buffered outputs before stopping,
 * call wt_pipeline_step() until it reports END.
 *
 * @param[in,out] pipeline Pipeline storage.
 * @retval ESP_OK Cleanup is complete.
 * @retval ESP_ERR_INVALID_ARG The handle is NULL.
 * @retval ESP_ERR_INVALID_STATE A lifecycle or step callback is in progress.
 * @return If cleanup fails, the error from the failed release or close callback.
 */
esp_err_t wt_pipeline_stop(wt_pipeline_t pipeline);

/**
 * @brief Stop and reset the object so its caller-owned storage can be reused.
 *
 * @param[in,out] pipeline Pipeline storage.
 * @retval ESP_OK Cleanup is complete and the object is zero-initialized again.
 * @retval ESP_ERR_INVALID_ARG The handle is NULL.
 * @retval ESP_ERR_INVALID_STATE A lifecycle or step callback is in progress.
 * @return If cleanup fails, its error and the object remains valid for a retry.
 */
esp_err_t wt_pipeline_deinit(wt_pipeline_t pipeline);

/* ==================== [Macros] ============================================ */

#ifdef __cplusplus
}
#endif

#endif // WT_PIPELINE_H
