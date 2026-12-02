/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "gfx.h"

#include <dirent.h>
#include <fnmatch.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/utsname.h>
#include <unistd.h>

#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))
#define NAME_LETTERS 28

static const char *env(const char *name, const char *otherwise)
{
	const char *v = getenv(name);

	return v && *v ? v : otherwise;
}

int gfx_i686(void)
{
	struct utsname u;
	const char *arch = getenv("WMOS_ARCH");

	if (arch && *arch)
		return strcmp(arch, "x86_64") != 0;
	return uname(&u) != 0 || strcmp(u.machine, "x86_64") != 0;
}

/* --- the cards --- */

/* the first line of a file, without its end */
static int read_line(const char *dir, const char *file, char *out, size_t size)
{
	char path[PATH_MAX];
	FILE *fp;
	int ok;

	snprintf(path, sizeof path, "%s/%s", dir, file);
	fp = fopen(path, "r");
	if (!fp)
		return 0;
	ok = fgets(out, (int)size, fp) != NULL;
	fclose(fp);
	if (ok)
		out[strcspn(out, "\r\n")] = '\0';
	return ok;
}

/* the name pci.ids gives the device of that vendor, "" none */
static void ids_name(const char *vendor, const char *device, char *out, size_t size)
{
	FILE *fp = fopen(env("WMOS_PCI_IDS", "/usr/share/hwdata/pci.ids"), "r");
	char line[512];
	size_t v = strlen(vendor), d = strlen(device);
	int in_vendor = 0;

	out[0] = '\0';
	if (!fp)
		return;
	while (fgets(line, sizeof line, fp)) {
		line[strcspn(line, "\r\n")] = '\0';
		if (line[0] != '\t' && line[0] != '#' && line[0]) {
			if (in_vendor)
				break;	/* its devices are over */
			in_vendor = strncmp(line, vendor, v) == 0 && line[v] == ' ';
		} else if (in_vendor && line[0] == '\t' && line[1] != '\t' && strncmp(line + 1, device, d) == 0 &&
			   line[1 + d] == ' ') {
			snprintf(out, size, "%s", line + 1 + d + strspn(line + 1 + d, " "));
			break;
		}
	}
	fclose(fp);
}

static void name_of(GfxCard *c)
{
	static const struct { const char *vendor, *name; } vendors[] = {
		{ "8086", "Intel" }, { "1002", "AMD" }, { "10de", "Nvidia" }, { "1af4", "QEMU" }, { "1b36", "QEMU" },
		{ "1234", "QEMU" }, { "15ad", "VMware" }, { "80ee", "VirtualBox" },
	};
	char name[256], brand[32], *open, *close;
	size_t n;
	int i;

	snprintf(brand, sizeof brand, "PCI %s", c->vendor);
	for (i = 0; i < COUNT(vendors); i++)
		if (strcmp(vendors[i].vendor, c->vendor) == 0)
			snprintf(brand, sizeof brand, "%s", vendors[i].name);
	ids_name(c->vendor, c->device, name, sizeof name);
	/* "Kaby Lake-U GT2 [HD Graphics 620]": what is in the brackets is the name people know */
	open = strchr(name, '[');
	close = open ? strchr(open, ']') : NULL;
	if (open && close && close > open + 1) {
		*close = '\0';
		memmove(name, open + 1, strlen(open + 1) + 1);
	}
	if (!*name)
		snprintf(name, sizeof name, "%s", c->device);
	/* NAME_LETTERS letters, not cut inside one */
	for (n = 0, i = 0; name[n] && i < NAME_LETTERS; n++)
		i += ((unsigned char)name[n] & 0xC0) != 0x80;
	while (name[n] && ((unsigned char)name[n] & 0xC0) == 0x80)
		n++;
	name[n] = '\0';
	snprintf(c->name, sizeof c->name, "%s %s", brand, name);
}

int gfx_detect(GfxCard *cards, int max)
{
	const char *pci = env("WMOS_PCI_DIR", "/sys/bus/pci/devices");
	struct dirent **entries;
	int count = scandir(pci, &entries, NULL, alphasort), i, n = 0;

	for (i = 0; i < count; i++) {
		char dir[PATH_MAX], class[32], link[PATH_MAX + 16], value[32], target[PATH_MAX];
		GfxCard *c = &cards[n];
		ssize_t len;

		snprintf(dir, sizeof dir, "%s/%s", pci, entries[i]->d_name);
		/* display controllers: VGA, 3D and others */
		if (n < max && entries[i]->d_name[0] != '.' && read_line(dir, "class", class, sizeof class) &&
		    strncmp(class, "0x03", 4) == 0 && read_line(dir, "vendor", value, sizeof value)) {
			snprintf(c->vendor, sizeof c->vendor, "%s", value + (strncmp(value, "0x", 2) ? 0 : 2));
			if (read_line(dir, "device", value, sizeof value)) {
				snprintf(c->device, sizeof c->device, "%s", value + (strncmp(value, "0x", 2) ? 0 : 2));
				snprintf(link, sizeof link, "%s/driver", dir);
				/* ".../drivers/i915": the name is its end */
				len = readlink(link, target, sizeof target - 1);
				if (len > 0) {
					target[len] = '\0';
					snprintf(c->driver, sizeof c->driver, "%.31s", strrchr(target, '/') ? strrchr(target, '/') + 1 : target);
				} else {
					snprintf(c->driver, sizeof c->driver, "-");
				}
				name_of(c);
				n++;
			}
		}
		free(entries[i]);
	}
	if (count >= 0)
		free(entries);
	return n;
}

/* --- the packages --- */

typedef struct {
	char *out;
	size_t size, len;
} List;

/* each package once, in the order they come */
static void add(List *l, const char *packages)
{
	char copy[256], *word, *save = NULL;

	snprintf(copy, sizeof copy, "%s", packages);
	for (word = strtok_r(copy, " ", &save); word; word = strtok_r(NULL, " ", &save)) {
		const char *p = l->out;
		size_t w = strlen(word);
		int seen = 0;

		while (!seen && (p = strstr(p, word)) != NULL) {
			seen = (p == l->out || p[-1] == ' ') && (p[w] == ' ' || !p[w]);
			p += w;
		}
		if (!seen && l->len < l->size)
			l->len += (size_t)snprintf(l->out + l->len, l->size - l->len, "%s%s", l->len ? " " : "", word);
	}
}

/* the device matches one of the patterns (shell patterns, as the ids of the kernel are hex) */
static int one_of(const char *device, const char *const *patterns)
{
	for (; *patterns; patterns++)
		if (fnmatch(*patterns, device, 0) == 0)
			return 1;
	return 0;
}

/* The oldest packages that do: none | old (VA-API of libva-intel-driver) | vulkan (the same,
 * with Vulkan) | media (intel-media-driver) | vpl (Quick Sync). An unknown card is a new one. */
static const char *intel_kind(const char *device)
{
	/* i8xx, i9xx, Pineview, GMA 500 to 3650 */
	static const char *const none[] = { "1132", "7121", "7123", "7125", "3577", "3582", "358e", "2562", "2572",
		"2582", "258a", "2592", "2772", "27a2", "27ae", "29b2", "29c2", "29d2", "a001", "a011", "8108", "8109",
		"0be?", NULL };
	/* 965, G45, Ironlake, Sandy Bridge */
	static const char *const old[] = { "2972", "2982", "2992", "29a2", "2a02", "2a12", "2a42", "2e??", "0042",
		"0046", "010?", "011?", "012?", NULL };
	/* Apollo Lake, Gemini Lake (before Haswell, whose numbers they share) */
	static const char *const atom_media[] = { "0a84", "1a84", "1a85", "5a84", "5a85", "3184", "3185", NULL };
	/* Ivy Bridge, Bay Trail, Haswell, Cherry Trail */
	static const char *const vulkan[] = { "015?", "016?", "0f3?", "04??", "0a??", "0c??", "0d??", "22b?", NULL };
	/* Broadwell, Skylake, Kaby Lake, Coffee Lake, Comet Lake, Ice Lake, Elkhart and Jasper Lake */
	static const char *const media[] = { "16??", "19??", "59??", "87c?", "3e??", "9b??", "8a??", "45??", "4e??",
		NULL };

	return one_of(device, none) ? "none" : one_of(device, old) ? "old" : one_of(device, atom_media) ? "media" :
		one_of(device, vulkan) ? "vulkan" : one_of(device, media) ? "media" : "vpl";
}

static void intel_packages(List *l, const char *kind)
{
	/* Arch Linux 32 has neither intel-media-driver nor vpl-gpu-rt */
	if (gfx_i686() && (strcmp(kind, "media") == 0 || strcmp(kind, "vpl") == 0))
		kind = "vulkan";
	if (strcmp(kind, "old") == 0)
		add(l, "libva-intel-driver");
	else if (strcmp(kind, "vulkan") == 0)
		add(l, "vulkan-intel libva-intel-driver");
	else if (strcmp(kind, "media") == 0)
		add(l, "vulkan-intel intel-media-driver");
	else if (strcmp(kind, "vpl") == 0)
		add(l, "vulkan-intel intel-media-driver libvpl vpl-gpu-rt");
	else if (strcmp(kind, "all") == 0)
		add(l, gfx_i686() ? "vulkan-intel libva-intel-driver" :
		    "vulkan-intel libva-intel-driver intel-media-driver libvpl vpl-gpu-rt");
}

/* nvidia-open drives Turing (GTX 16, RTX 20) and later only */
static int nvidia_open(const char *device)
{
	return !gfx_i686() && strtol(device, NULL, 16) >= 0x1e00;
}

static void nouveau_packages(List *l, const char *device)
{
	/* the Vulkan of nouveau: Kepler and later, or Turing and later in the mesa of Arch Linux 32 */
	static const char *const kepler[] = { "0f[c-f]?", "10[0-3]?", "11[89a-f]?", "12[89ab]?", "1[3-9a-f]??",
		"[2-9a-f]???", NULL };

	if (gfx_i686() ? strtol(device, NULL, 16) >= 0x1e00 : one_of(device, kepler))
		add(l, "vulkan-nouveau");
}

/* vendor: of the cards to consider, NULL all; without_open: leave out those nvidia-open drives */
static void card_packages(List *l, const GfxCard *cards, int n, const char *vendor, int without_open)
{
	int i;

	for (i = 0; i < n; i++) {
		const GfxCard *c = &cards[i];

		if (vendor && strcmp(vendor, c->vendor))
			continue;
		if (strcmp(c->vendor, "8086") == 0)
			intel_packages(l, intel_kind(c->device));
		else if (strcmp(c->vendor, "1002") == 0 && strcmp(c->driver, "radeon"))
			add(l, "vulkan-radeon");	/* "radeon": cards older than GCN, without Vulkan */
		else if (strcmp(c->vendor, "10de") == 0 && !(without_open && nvidia_open(c->device)))
			nouveau_packages(l, c->device);
	}
}

static int has_vendor(const GfxCard *cards, int n, const char *vendor)
{
	int i;

	for (i = 0; i < n; i++)
		if (strcmp(cards[i].vendor, vendor) == 0)
			return 1;
	return 0;
}

static int has_nvidia_open(const GfxCard *cards, int n)
{
	int i;

	for (i = 0; i < n; i++)
		if (strcmp(cards[i].vendor, "10de") == 0 && nvidia_open(cards[i].device))
			return 1;
	return 0;
}

int gfx_packages(const GfxCard *cards, int n, const char *choice, const char *kernel, char *out, size_t size,
		 const char **problem)
{
	List l = { out, size, 0 };
	char headers[64];

	out[0] = '\0';
	*problem = NULL;
	add(&l, "mesa");
	if (strcmp(choice, "auto") == 0) {
		card_packages(&l, cards, n, NULL, 0);
	} else if (strcmp(choice, "all") == 0) {
		intel_packages(&l, "all");
		add(&l, "vulkan-radeon vulkan-nouveau");
	} else if (strcmp(choice, "intel") == 0) {
		if (has_vendor(cards, n, "8086"))
			card_packages(&l, cards, n, "8086", 0);
		else
			intel_packages(&l, "all");
	} else if (strcmp(choice, "amd") == 0) {
		if (has_vendor(cards, n, "1002"))
			card_packages(&l, cards, n, "1002", 0);
		else
			add(&l, "vulkan-radeon");
	} else if (strcmp(choice, "nouveau") == 0) {
		if (has_vendor(cards, n, "10de"))
			card_packages(&l, cards, n, "10de", 0);
		else
			add(&l, "vulkan-nouveau");
	} else if (strcmp(choice, "nvidia") == 0) {
		if (!has_nvidia_open(cards, n)) {
			*problem = "nvidia-open needs a GTX 16, RTX 20 or newer card";
			return -1;
		}
		/* the other card of a hybrid notebook draws the screen */
		card_packages(&l, cards, n, NULL, 1);
		snprintf(headers, sizeof headers, "nvidia-open-dkms %s-headers libva-nvidia-driver", kernel);
		add(&l, headers);
	} else if (strcmp(choice, "vm")) {
		*problem = "unknown graphics choice";
		return -1;
	}
	return 0;
}

int gfx_options(const GfxCard *cards, int n, GfxOption *out, int max)
{
	static const char *const always[] = { "all", "intel", "amd", "nouveau" };
	int i, k, count = 0;

	if (max < 7)
		return 0;
	memset(out, 0, sizeof *out * (size_t)max);
	snprintf(out[count].value, sizeof out[count].value, "auto");
	for (i = 0; i < n; i++) {
		size_t len = strlen(out[count].cards);

		for (k = 0; k < i && strcmp(cards[k].name, cards[i].name); k++)
			;
		if (k == i)	/* each name once */
			snprintf(out[count].cards + len, sizeof out[count].cards - len, "%s%s", len ? " + " : "", cards[i].name);
	}
	count++;
	for (i = 0; i < COUNT(always); i++)
		snprintf(out[count++].value, sizeof out[0].value, "%s", always[i]);
	if (has_nvidia_open(cards, n))
		snprintf(out[count++].value, sizeof out[0].value, "nvidia");
	snprintf(out[count++].value, sizeof out[0].value, "vm");
	return count;
}
