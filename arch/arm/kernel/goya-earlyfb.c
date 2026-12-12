// SPDX-License-Identifier: GPL-2.0
/*
 * goyawifi: minimal boot console on the framebuffer the UEFI firmware left
 * at 0x17000000 (1024x600, 32 bpp, stride 4096). Enabled with "goyafb" on
 * the command line. Before paging_init each text row is mapped with
 * early_ioremap while it is drawn (ARM has no late fixmap for early_ioremap,
 * so output stops from early_ioremap_reset() until paging_init is done).
 * The framebuffer is put into the kernel's linear map, which is used from then
 * on (with a cache flush after each row). No scrolling: when the
 * last row is reached it starts again at the top. The bottom 56 pixel rows are
 * left alone for the boot-stage bars.
 */
#include <linux/console.h>
#include <linux/font.h>
#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/types.h>
#include <linux/memblock.h>
#include <asm/cacheflush.h>
#include <asm/early_ioremap.h>
#include <asm/memory.h>

#define GFB_BASE	0x17000000UL
#define GFB_STRIDE	4096
#define GFB_WIDTH	1024
#define GFB_TEXT_H	544

static const struct font_desc *gfb_font;
static int gfb_col, gfb_row, gfb_rows, gfb_cols;
#define GFB_SIZE	(600 * GFB_STRIDE)

static bool gfb_paused, gfb_off;
static u8 *gfb_linear;

void __init goya_earlyfb_before_paging(void)
{
	if (!gfb_font)
		return;
	gfb_paused = true;
	/* let map_lowmem() map the firmware framebuffer, and keep the allocator off it */
	memblock_add(GFB_BASE, GFB_SIZE);
	memblock_clear_nomap(GFB_BASE, GFB_SIZE);
	memblock_reserve(GFB_BASE, GFB_SIZE);
}

void __init goya_earlyfb_after_paging(void)
{
	if (!gfb_font)
		return;
	gfb_linear = phys_to_virt(GFB_BASE);
	gfb_paused = false;
}

static u32 *gfb_map_row(int row)
{
	unsigned long off = (unsigned long)row * gfb_font->height * GFB_STRIDE;

	if (gfb_linear)
		return (u32 *)(gfb_linear + off);
	return early_ioremap(GFB_BASE + off, gfb_font->height * GFB_STRIDE);
}

static void gfb_unmap(u32 *p)
{
	if (gfb_linear)
		__cpuc_flush_dcache_area(p, gfb_font->height * GFB_STRIDE);
	else
		early_iounmap(p, gfb_font->height * GFB_STRIDE);
}

static void gfb_clear_row(int row)
{
	u32 *p = gfb_map_row(row);
	int i;

	if (!p)
		return;
	for (i = 0; i < gfb_font->height * GFB_STRIDE / 4; i++)
		p[i] = 0xff000000;
	gfb_unmap(p);
}

static void gfb_draw(u32 *band, int col, unsigned char c)
{
	const u8 *glyph = (const u8 *)gfb_font->data + c * gfb_font->height;
	int x, y;

	for (y = 0; y < gfb_font->height; y++) {
		u32 *line = band + y * (GFB_STRIDE / 4) + col * 8;

		for (x = 0; x < 8; x++)
			line[x] = (glyph[y] & (0x80 >> x)) ? 0xffffffff : 0xff000000;
	}
}

static void gfb_newline(void)
{
	gfb_col = 0;
	gfb_row = (gfb_row + 1) % gfb_rows;
	gfb_clear_row(gfb_row);
}

static void gfb_write(struct console *con, const char *s, unsigned int n)
{
	if (gfb_paused || gfb_off)
		return;
	while (n) {
		u32 *band = NULL;

		while (n && *s != '\n' && gfb_col < gfb_cols) {
			if (*s != '\r') {
				if (!band) {
					band = gfb_map_row(gfb_row);
					if (!band)
						return;
				}
				gfb_draw(band, gfb_col++, *s);
			}
			s++;
			n--;
		}
		if (band)
			gfb_unmap(band);
		if (n && *s == '\n') {
			s++;
			n--;
			gfb_newline();
		} else if (gfb_col >= gfb_cols) {
			gfb_newline();
		}
	}
}

static struct console gfb_console = {
	.name	= "goyafb",
	.write	= gfb_write,
	.flags	= CON_PRINTBUFFER | CON_BOOT,
	.index	= -1,
};

static int __init gfb_setup(char *arg)
{
	gfb_font = find_font("VGA8x16");
	if (!gfb_font)
		return 0;
	gfb_cols = GFB_WIDTH / 8;
	gfb_rows = GFB_TEXT_H / gfb_font->height;
	gfb_row = 0;
	gfb_col = 0;
	gfb_clear_row(0);
	register_console(&gfb_console);
	return 0;
}
early_param("goyafb", gfb_setup);

/* early_ioremap() is __init code: stop before free_initmem() */
static int __init gfb_stop(void)
{
	if (gfb_font && !gfb_linear) {
		pr_info("goyafb: early console stops here (init memory is freed next)\n");
		gfb_off = true;
	}
	return 0;
}
late_initcall_sync(gfb_stop);
