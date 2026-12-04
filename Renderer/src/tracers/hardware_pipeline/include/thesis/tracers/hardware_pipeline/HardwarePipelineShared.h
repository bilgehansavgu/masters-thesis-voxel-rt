/* Side: Shared */
/* ============================================================================
 * OPTIONAL REFERENCE (outside the 38-file core reading order)
 * ============================================================================
 * PURPOSE:
 * Shared descriptor binding for the 3 Vulkan Ray Tracing Pipeline tracers
 * (`hardware_pipeline`, `hardware_pipeline_reorder_hit`, and
 * `hardware_pipeline_reorder_box`). Binds the exact same GPU TLAS at binding 2.
 * ============================================================================
 */
/* What the C++ side and the shaders of the hardware pipeline tracers both know: the ONLY place these
 * numbers are written. Read by HardwarePipelineTracer.cpp and the shaders in ../../../../shaders/.
 * Like thesis/shared/Bindings.h, this file may contain nothing but #defines and comments.
 */
#ifndef THESIS_TRACERS_HARDWARE_PIPELINE_SHARED_H
#define THESIS_TRACERS_HARDWARE_PIPELINE_SHARED_H

/* Bindings of the tracer itself, inside THESIS_BINDING_TRACER_FIRST .. THESIS_BINDING_TRACER_LAST. */
#define THESIS_BINDING_HARDWARE_PIPELINE_SCENE 2 /* the GPU-built search structure */

#endif
