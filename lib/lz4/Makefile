ccflags-y += -O3

obj-$(CONFIG_LZ4_COMPRESS) += lz4_compress.o
obj-$(CONFIG_LZ4HC_COMPRESS) += lz4hc_compress.o
obj-$(CONFIG_LZ4_DECOMPRESS) += lz4_decompress.o

# The rest of the kernel is built without unaligned loads and stores; here
# they make decompression (zram!) two to three times faster. ARMv7 does them
# in hardware on normal memory.
ifeq ($(CONFIG_ARM)$(CONFIG_CPU_V7),yy)
ccflags-y += $(call cc-option,-munaligned-access) $(call cc-option,-mtune=cortex-a9)
endif
