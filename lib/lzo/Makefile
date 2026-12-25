lzo_compress-objs := lzo1x_compress.o
lzo_decompress-objs := lzo1x_decompress_safe.o

obj-$(CONFIG_LZO_COMPRESS) += lzo_compress.o
obj-$(CONFIG_LZO_DECOMPRESS) += lzo_decompress.o

# The rest of the kernel is built without unaligned loads and stores; here
# they make decompression (zram!) two to three times faster. ARMv7 does them
# in hardware on normal memory.
ifeq ($(CONFIG_ARM)$(CONFIG_CPU_V7),yy)
ccflags-y += $(call cc-option,-munaligned-access) $(call cc-option,-mtune=cortex-a9)
endif
