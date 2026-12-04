/* Side: Shared */
/* ============================================================================
 * OPTIONAL REFERENCE (outside the 38-file core reading order)
 * ============================================================================
 * PURPOSE:
 * Shared descriptor binding and stack constants for the Software Binary BVH
 * (`software_bvh`).
 *
 * WHY HAVE A SOFTWARE BVH IN THIS THESIS?
 * The GPU's hardware RT cores ALSO traverse a BVH over the exact same primitive
 * AABBs! Comparing `software_bvh` vs. `hardware` isolates the speedup coming
 * purely from fixed-function silicon (RT cores + driver BVH layout) versus
 * running a clean binary BVH in regular shader compute units — separate from
 * algorithmic differences between BVH, Octree, and Uniform Grid!
 * ============================================================================
 */
/* Numbers of the BVH of the BVH tracer: the ONLY place they are written.
 *
 * Read by the C++ builder (src/tracers/software_bvh) and by trace_software_bvh.slang.
 * Like thesis/shared/Bindings.h, this file may contain nothing but #defines and comments.
 */
#ifndef THESIS_TRACERS_BVH_SHARED_H
#define THESIS_TRACERS_BVH_SHARED_H

/* Bindings of the tracer itself, inside THESIS_BINDING_TRACER_FIRST .. THESIS_BINDING_TRACER_LAST. */
#define THESIS_BINDING_BVH_NODES 2 /* the nodes */

/* BvhNode.primitive of an inner node. */
#define THESIS_BVH_NO_PRIMITIVE 0xFFFFFFFF

/* Entries of the stack that the shader keeps for each ray. The walk goes to the nearer child
 * first and puts the other one on the stack, so it needs at most one entry for each level of
 * the tree. The tracer refuses a tree that is deeper. */
#define THESIS_BVH_STACK_SIZE 64

#endif
