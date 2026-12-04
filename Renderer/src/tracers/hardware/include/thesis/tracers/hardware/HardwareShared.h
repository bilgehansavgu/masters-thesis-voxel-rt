/* Side: Shared */
/* ============================================================================
 * OPTIONAL REFERENCE (outside the 38-file core reading order)
 * ============================================================================
 * PURPOSE:
 * Shared descriptor binding number for the inline Vulkan RayQuery tracer
 * (`hardware`). Unlike the software tracers (which bind node/item SSBOs),
 * the hardware tracer binds a single opaque Top-Level Acceleration Structure
 * (`VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR`) at binding 2.
 * ============================================================================
 */
/* What the C++ side and the shader of the hardware tracer both know: the ONLY place these numbers
 * are written. Read by HardwareTracer.cpp and trace_hardware.slang. Like thesis/shared/Bindings.h,
 * this file may contain nothing but #defines and comments.
 */
#ifndef THESIS_TRACERS_HARDWARE_SHARED_H
#define THESIS_TRACERS_HARDWARE_SHARED_H

/* Bindings of the tracer itself, inside THESIS_BINDING_TRACER_FIRST .. THESIS_BINDING_TRACER_LAST. */
#define THESIS_BINDING_HARDWARE_SCENE 2 /* the GPU-built search structure */

#endif
