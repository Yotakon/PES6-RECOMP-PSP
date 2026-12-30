@AGENTS.md

Architecture Context: This project uses a custom Vulkan rendering engine (NOT a direct PSP GE emulation layer) running on Android, targeting Qualcomm Adreno 650 (Snapdragon 865/870, TBDR architecture) at a locked 60 FPS. Previous implementations were written without hardware-specific optimizations for Adreno 650.

Mandatory Adreno 650 Refactoring Rules:

1. TBDR Render Pass Discipline: Audit the custom renderer to minimize VkRenderPass splits. Use subpasses where passes consume the previous output, and set LOAD_OP_DONT_CARE / STORE_OP_DONT_CARE on transient depth/color attachments to prevent GMEM ↔ DDR memory traffic.

2. Bandwidth & Texture Formats: Eliminate uncompressed RGBA8 textures in hot paths whenever possible. Support and prioritize hardware-compressed formats (ASTC or ETC2) with proper mipmaps to prevent texture cache thrashing on the Adreno 650.

3. CPU Command Recording Overhead: Sort draw calls by pipeline and texture atlas (.p6tex / material) to minimize vkCmdBindPipeline and vkCmdBindDescriptorSets calls. Use vkCmdPushConstants for per-object transforms/bone offsets instead of updating descriptor sets per draw.

4. GPU Skinning & Persistent Buffers: Keep all skeletal skinning on the GPU inside a single vertex shader pass. Use persistently mapped double/triple-buffered ring buffers (HOST_VISIBLE | HOST_COHERENT) for dynamic uniforms and bone matrices — zero malloc/new, zero VkBuffer recreation, and zero VkDeviceWaitIdle inside the frame loop.

5. Shader Precision (FP16): Audit all GLSL/SPIR-V fragment shaders. Downgrade UVs, vertex colors, normals, and lighting calculations to mediump (float16), reserving highp strictly for vertex positions, skinning matrices, and depth.

6. Data-Driven Changes: Never refactor blindly. Add lightweight CPU frame timers and GPU VkQueryPool timestamps to isolate whether the current frame drop is CPU-bound, bandwidth-bound (GMEM/textures), or ALU/overdraw-bound before applying each change.
