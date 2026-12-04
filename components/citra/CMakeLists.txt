idf_component_register(SRCS gfx.c rig.c INCLUDE_DIRS ".")
# Float-only maths for the ESP32 FPU; without errno, sqrtf compiles to the FPU instruction.
target_compile_options(${COMPONENT_LIB} PRIVATE -fsingle-precision-constant -fno-math-errno)
