// SPDX-License-Identifier: GPL-2.0-only

/*
 *  Linux logo to be displayed on boot
 *
 *  Copyright (C) 1996 Larry Ewing (lewing@isc.tamu.edu)
 *  Copyright (C) 1996,1998 Jakub Jelinek (jj@sunsite.mff.cuni.cz)
 *  Copyright (C) 2001 Greg Banks <gnb@alphalink.com.au>
 *  Copyright (C) 2001 Jan-Benedict Glaw <jbglaw@lug-owl.de>
 *  Copyright (C) 2003 Geert Uytterhoeven <geert@linux-m68k.org>
 */

#include <linux/linux_logo.h>
#include <linux/stddef.h>
#include <linux/module.h>
#include <linux/firmware.h>
#include <linux/init.h>
#include <linux/ktime.h>
#include <linux/vmalloc.h>

#ifdef CONFIG_M68K
#include <asm/setup.h>
#endif

static bool nologo;
module_param(nologo, bool, 0);
MODULE_PARM_DESC(nologo, "Disables startup logo");

#ifdef CONFIG_LOGO_LINUX_CLUT224
/*
 * A boot logo the user can change without a kernel build: boot-logo.ppm from
 * the firmware search path - in practice the initramfs, read before root is
 * mounted - drawn in place of the built-in one. A binary PPM (P6, maxval 255)
 * of at most 224 colours; reduce the colours before, not here. Read once at
 * late init, before the display binds; no file, or one that does not parse,
 * leaves the built-in logo, as before. request_firmware_direct: a missing
 * file must never wait on a usermode helper.
 */
#define FILE_LOGO_NAME	"boot-logo.ppm"
#define FILE_LOGO_MAX	2048		/* per side; fbcon drops one larger than the screen */
#define FILE_LOGO_COLORS	224		/* CLUT224: indexes 32..255 */
#define FILE_LOGO_SLOTS	512		/* hash slots, > 2 x FILE_LOGO_COLORS */

static struct linux_logo file_logo;

/* The next header number, skipping whitespace and # comments. */
static const u8 *ppm_num(const u8 *p, const u8 *end, unsigned int *v)
{
	for (;;) {
		while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r'))
			p++;
		if (p < end && *p == '#') {
			while (p < end && *p != '\n')
				p++;
			continue;
		}
		break;
	}
	if (p >= end || *p < '0' || *p > '9')
		return NULL;
	for (*v = 0; p < end && *p >= '0' && *p <= '9'; p++) {
		if (*v > 100000)
			return NULL;
		*v = *v * 10 + (*p - '0');
	}
	return p;
}

static int __init file_logo_load(void)
{
	static u32 key[FILE_LOGO_SLOTS] __initdata;	/* rgb + 1; 0 = empty */
	static u8 idx[FILE_LOGO_SLOTS] __initdata;
	const struct firmware *fw;
	const u8 *p, *end;
	unsigned int w, h, max, n = 0, i;
	unsigned char *clut, *data;
	ktime_t t0 = ktime_get();

	if (nologo || request_firmware_direct(&fw, FILE_LOGO_NAME, NULL))
		return 0;
	p = fw->data;
	end = p + fw->size;
	if (fw->size < 2 || p[0] != 'P' || p[1] != '6' ||
	    !(p = ppm_num(p + 2, end, &w)) || !(p = ppm_num(p, end, &h)) ||
	    !(p = ppm_num(p, end, &max)) || p >= end || max != 255 ||
	    !w || !h || w > FILE_LOGO_MAX || h > FILE_LOGO_MAX ||
	    (size_t)(end - ++p) < (size_t)w * h * 3) {
		pr_warn("logo: %s is not a P6 PPM, maxval 255, up to %ux%u\n",
			FILE_LOGO_NAME, FILE_LOGO_MAX, FILE_LOGO_MAX);
		goto out;
	}
	clut = kmalloc(FILE_LOGO_COLORS * 3, GFP_KERNEL);
	data = vmalloc(w * h);
	if (!clut || !data)
		goto fail;
	for (i = 0; i < w * h; i++, p += 3) {
		u32 rgb = (p[0] << 16 | p[1] << 8 | p[2]) + 1;
		unsigned int s = (rgb * 2654435761u) >> 23;	/* top 9 bits */

		while (key[s] && key[s] != rgb)
			s = (s + 1) % FILE_LOGO_SLOTS;
		if (!key[s]) {
			if (n == FILE_LOGO_COLORS) {
				pr_warn("logo: %s has more than %u colours\n",
					FILE_LOGO_NAME, FILE_LOGO_COLORS);
				goto fail;
			}
			key[s] = rgb;
			idx[s] = n;
			memcpy(clut + n++ * 3, p, 3);
		}
		data[i] = idx[s] + 32;		/* as pnmtologo writes them */
	}
	file_logo = (struct linux_logo){
		.type = LINUX_LOGO_CLUT224, .width = w, .height = h,
		.clutsize = n, .clut = clut, .data = data,
	};
	pr_info("logo: %s %ux%u, %u colours, %lld us\n", FILE_LOGO_NAME, w, h, n,
		ktime_us_delta(ktime_get(), t0));
	goto out;
fail:
	kfree(clut);
	vfree(data);
out:
	release_firmware(fw);
	return 0;
}
late_initcall(file_logo_load);
#endif

/*
 * The logos stay resident (pnmtologo emits them without __initconst): the
 * display can bind from deferred probe after late init - on the RG Rotate
 * fbcon only arrives while the kernel waits for root - and a boot logo
 * marked freed by then never shows.
 */
const struct linux_logo * __ref fb_find_logo(int depth)
{
	const struct linux_logo *logo = NULL;

	if (nologo)
		return NULL;

#ifdef CONFIG_LOGO_LINUX_MONO
	if (depth >= 1)
		logo = &logo_linux_mono;
#endif
	
#ifdef CONFIG_LOGO_LINUX_VGA16
	if (depth >= 4)
		logo = &logo_linux_vga16;
#endif
	
#ifdef CONFIG_LOGO_LINUX_CLUT224
	if (depth >= 8)
		logo = file_logo.data ? &file_logo : &logo_linux_clut224;
#endif

	return logo;
}
EXPORT_SYMBOL_GPL(fb_find_logo);
