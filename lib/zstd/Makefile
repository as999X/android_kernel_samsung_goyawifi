obj-$(CONFIG_ZSTD_COMPRESS) += zstd_compress.o
obj-$(CONFIG_ZSTD_DECOMPRESS) += zstd_decompress.o

ccflags-y += -O3

zstd_compress-y := fse_compress.o huf_compress.o compress.o \
		   entropy_common.o fse_decompress.o zstd_common.o
zstd_decompress-y := huf_decompress.o decompress.o \
		     entropy_common.o fse_decompress.o zstd_common.o

# The rest of the kernel is built without unaligned loads and stores; here
# they make decompression (zram!) two to three times faster. ARMv7 does them
# in hardware on normal memory.
ifeq ($(CONFIG_ARM)$(CONFIG_CPU_V7),yy)
ccflags-y += $(call cc-option,-munaligned-access) $(call cc-option,-mtune=cortex-a9)
endif
