// SPDX-License-Identifier: GPL-2.0
/*
 * The first loader (S-Boot) says in its command line when the tablet was only
 * started because a charger was plugged in (lpm_boot=1). With an appended
 * device tree that command line is lost. Write it into the place that the tree
 * has for it: "GOYABOOT:none....." becomes "GOYABOOT:charger..".
 *
 * Caches are off: bytes only. No globals: the GOT is not fixed up yet.
 */
static int same(const unsigned char *p, unsigned int a, unsigned int b)
{
	return p[0] == (a >> 24) && p[1] == ((a >> 16) & 255) &&
	       p[2] == ((a >> 8) & 255) && p[3] == (a & 255) &&
	       p[4] == (b >> 24) && p[5] == ((b >> 16) & 255) &&
	       p[6] == ((b >> 8) & 255) && p[7] == (b & 255);
}

void goya_tell(const unsigned int *t, unsigned char *dtb)
{
	unsigned int words = 0, i, len;
	const unsigned char *c;
	volatile unsigned char *o;

	if (!t || ((unsigned long)t & 3) || (unsigned long)t >= 0x40000000 ||
	    t[1] != 0x54410001)
		return;
	while (t[0] && t[1] != 0x54410009) {
		words += t[0];
		if (t[0] < 2 || words > 4096)
			return;
		t += t[0];
	}
	if (!t[0] || t[0] > 1024)
		return;
	c = (const unsigned char *)(t + 2);
	len = (t[0] - 2) * 4;
	for (i = 0; i + 10 <= len && c[i]; i++)
		if (same(c + i, 0x6c706d5f, 0x626f6f74) &&	/* lpm_ boot */
		    c[i + 8] == '=' && c[i + 9] == '1')
			goto found;
	return;
found:
	for (i = 0; i < 131072; i++)
		if (dtb[i] == 'G' && same(dtb + i, 0x474f5941, 0x424f4f54) && dtb[i + 8] == ':') {	/* GOYA BOOT */
			o = dtb + i + 9;
			o[0] = 'c'; o[1] = 'h'; o[2] = 'a'; o[3] = 'r';
			o[4] = 'g'; o[5] = 'e'; o[6] = 'r';
			return;
		}
}
