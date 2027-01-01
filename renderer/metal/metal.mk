# The Metal files of librenderer (docs/renderer-metal.md). They are Objective-C with ARC, so they compile apart from
# the renderer's C units, and join the library as objects.
METAL_OBJS :=
METAL_LIBS :=
ifeq ($(GL_BACKEND),metal)
HDR_CFLAGS := -DBZ_HDR_METAL
METAL_OBJS := $(patsubst %.m,$(OBJ_DIR)/%.o,$(sort $(wildcard renderer/metal/*.m)))
METAL_CFLAGS := -DBZ_METALFX
METAL_LIBS := $(METAL_OBJS) -framework Metal -framework QuartzCore -framework Foundation -weak_framework MetalFX
$(METAL_OBJS): $(OBJ_DIR)/%.o: %.m $(OBJ_DIR)/renderer/flags
	@mkdir -p $(@D)
	@$(CC) $(CFLAGS) $(HDR_CFLAGS) -fobjc-arc -MMD -MP -c -o $@ $<
-include $(wildcard $(METAL_OBJS:.o=.d))
endif
