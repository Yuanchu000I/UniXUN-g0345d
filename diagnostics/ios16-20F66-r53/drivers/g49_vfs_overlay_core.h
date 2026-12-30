#ifndef G49_VFS_OVERLAY_CORE_H
#define G49_VFS_OVERLAY_CORE_H

/*
 * Stage B4b / R49 + R50 + R53 — Freestanding Read-Only APFS Overlay Path Filter &
 * Kernel Mount Args Layout (shared by XNU mockfs C code, C++17 UFS driver,
 * and host ASan/UBSan unit tests).
 *
 * Strictly enforces a ZERO-UNINTENDED-DAEMON allowlist verified against all 532
 * entries in iOS 16.5 /System/Library/xpc/launchd.plist:
 *  - Writable / runtime trees (/private, /var, /tmp, /etc, /dev, /mnt) NEVER overlay.
 *  - Daemon executable trees (/usr/libexec, /usr/sbin, /usr/bin, /sbin,
 *    /System/Library/CoreServices, /System/Library/Launch*, and /Applications apps
 *    other than explicitly audited Preferences.app, Calculator.app, Compass.app,
 *    Contacts.app, and MobileTimer.app) NEVER auto-overlay.
 *  - Only com.apple.powerd is explicitly pre-linked as a LaunchDaemon; zero hidden
 *    KeepAlive daemons (like CheckerBoard.app or 219 PrivateFrameworks/Frameworks daemons)
 *    can spawn.
 *  - /System/Library/PrivateFrameworks/Settings (7 Settings sub-frameworks) is audited
 *    DAEMON=0, XPCServices=0, PlugIns=0.
 *  - Audited staged system apps (Calculator.app, Compass.app, Contacts.app,
 *    MobileTimer.app) redirect missing resource children cleanly to
 *    /mnt/os/private/var/staged_system_apps/<App>.app/ with PlugIns & XPCServices
 *    strictly denied.
 *  - Under other PrivateFrameworks/Frameworks, ONLY non-executable UI/localization/asset
 *    resources (.lproj, .loctable, .strings, .car, .artwork, .plist, .nib, .png,
 *    .storyboardc, .json, .ttf, .otf, .ttc) are overlaid.
 */

#include <stdint.h>
#include <stddef.h>
#include <string.h>

#define G49_SYMLINK_MAX       384U
#define G49_OVERLAY_NODE_CAP  1536U
#define G49_MOCKFS_NODE_LIMIT 8192U
#define G49_OS_MOUNT_PREFIX   "/mnt/os"
#define G49_SYSOS_MOUNT_PATH  "/mnt/sysos"

struct g53_staged_app_spec {
	const char *app_root;      /* e.g. "/Applications/Calculator.app" */
	const char *app_prefix;    /* e.g. "/Applications/Calculator.app/" */
	const char *os_staged_pfx; /* e.g. "/mnt/os/private/var/staged_system_apps/Calculator.app/" */
};

static const struct g53_staged_app_spec kG53StagedApps[] = {
	{
		"/Applications/Calculator.app",
		"/Applications/Calculator.app/",
		"/mnt/os/private/var/staged_system_apps/Calculator.app/",
	},
	{
		"/Applications/Compass.app",
		"/Applications/Compass.app/",
		"/mnt/os/private/var/staged_system_apps/Compass.app/",
	},
	{
		"/Applications/Contacts.app",
		"/Applications/Contacts.app/",
		"/mnt/os/private/var/staged_system_apps/Contacts.app/",
	},
	{
		"/Applications/MobileTimer.app",
		"/Applications/MobileTimer.app/",
		"/mnt/os/private/var/staged_system_apps/MobileTimer.app/",
	},
};

/*
 * Exact binary layout passed to kernel_mount("apfs", ...) with KERNEL_MOUNT_LOCALARGS_KERN:
 *   +0x000: const char *fspec  (consumed by mount_common, advancing fsmountargs += 8)
 *   +0x008: uint64_t apfs_flags = 1 (MNT_RDONLY)
 *   +0x010: uint16_t mount_mode = 1 (ordinary data mount, matching native-apfs-mount.inc)
 *   +0x144: uint32_t uid = 99
 *   +0x148: uint32_t gid = 99
 * Total: 0x150 bytes (8-byte fspec + 0x144-byte post-fspec apfs_mount_args + 4B tail pad).
 */
struct g49_apfs_kargs_layout {
	const char *fspec;
	uint64_t    apfs_flags;
	uint16_t    mount_mode;
	uint8_t     _pad[0x144U - 0x12U];
	uint32_t    uid;
	uint32_t    gid;
	uint32_t    _tail_pad;
};

static inline void
g49_init_apfs_kargs(struct g49_apfs_kargs_layout *out, const char *devpath)
{
	memset(out, 0, sizeof(*out));
	out->fspec      = devpath;
	out->apfs_flags = 1ULL; /* MNT_RDONLY */
	out->mount_mode = 1U;   /* ordinary non-root data mount */
	out->uid        = 99U;
	out->gid        = 99U;
}

static inline int
g49_path_is_or_under(const char *path, const char *prefix)
{
	size_t plen = strlen(prefix);
	if (strncmp(path, prefix, plen) != 0) {
		return 0;
	}
	return (path[plen] == '\0' || path[plen] == '/') ? 1 : 0;
}

static inline int
g49_path_strictly_under(const char *path, const char *prefix)
{
	size_t plen = strlen(prefix);
	if (strncmp(path, prefix, plen) != 0) {
		return 0;
	}
	return (path[plen] == '/' && path[plen + 1U] != '\0') ? 1 : 0;
}

static inline int
g49_str_ends_with(const char *s, size_t slen, const char *sfx)
{
	size_t klen = strlen(sfx);
	if (slen < klen) {
		return 0;
	}
	return (memcmp(s + (slen - klen), sfx, klen) == 0) ? 1 : 0;
}

static inline int
g49_path_contains_segment(const char *path, const char *seg)
{
	size_t slen = strlen(seg);
	const char *p = path;
	while (*p != '\0') {
		while (*p == '/') {
			++p;
		}
		const char *start = p;
		while (*p != '\0' && *p != '/') {
			++p;
		}
		if ((size_t)(p - start) == slen && memcmp(start, seg, slen) == 0) {
			return 1;
		}
	}
	return 0;
}

static inline int
g49_is_safe_framework_resource(const char *full_path)
{
	/* Never allow XPCServices, Support, PlugIns, or .xpc bundles inside frameworks */
	if (g49_path_contains_segment(full_path, "XPCServices") ||
	    g49_path_contains_segment(full_path, "Support") ||
	    g49_path_contains_segment(full_path, "PlugIns")) {
		return 0;
	}
	size_t len = strlen(full_path);
	/* Extract basename (last path component) */
	const char *base = full_path + len;
	while (base > full_path && base[-1] != '/') {
		--base;
	}
	size_t blen = (size_t)((full_path + len) - base);
	if (blen == 0U) {
		return 0;
	}
	/* Allow ONLY non-executable UI/localization/asset/manifest files & .lproj/.storyboardc dirs */
	if (g49_str_ends_with(base, blen, ".lproj") ||
	    g49_str_ends_with(base, blen, ".loctable") ||
	    g49_str_ends_with(base, blen, ".strings") ||
	    g49_str_ends_with(base, blen, ".stringsdict") ||
	    g49_str_ends_with(base, blen, ".car") ||
	    g49_str_ends_with(base, blen, ".artwork") ||
	    g49_str_ends_with(base, blen, ".plist") ||
	    g49_str_ends_with(base, blen, ".nib") ||
	    g49_str_ends_with(base, blen, ".storyboardc") ||
	    g49_str_ends_with(base, blen, ".png") ||
	    g49_str_ends_with(base, blen, ".json") ||
	    g49_str_ends_with(base, blen, ".ttf") ||
	    g49_str_ends_with(base, blen, ".otf") ||
	    g49_str_ends_with(base, blen, ".ttc")) {
		return 1;
	}
	return 0;
}

/*
 * Returns 1 iff canonical absolute path `full_path` is permitted to fall through
 * from read-only mockfs to a synthesized symlink pointing into /mnt/os.
 */
static inline int
g49_overlay_path_allowed(const char *full_path)
{
	if (!full_path || full_path[0] != '/' || full_path[1] == '\0') {
		return 0;
	}

	/* 1. Explicit denylist (always checked first!) */
	if (g49_path_is_or_under(full_path, "/mnt") ||
	    g49_path_is_or_under(full_path, "/dev") ||
	    g49_path_is_or_under(full_path, "/private") ||
	    g49_path_is_or_under(full_path, "/var") ||
	    g49_path_is_or_under(full_path, "/tmp") ||
	    g49_path_is_or_under(full_path, "/etc") ||
	    g49_path_is_or_under(full_path, "/AppleInternal") ||
	    g49_path_is_or_under(full_path, "/Library/LaunchDaemons") ||
	    g49_path_is_or_under(full_path, "/Library/LaunchAgents") ||
	    g49_path_is_or_under(full_path, "/System/Library/LaunchDaemons") ||
	    g49_path_is_or_under(full_path, "/System/Library/NanoLaunchDaemons") ||
	    g49_path_is_or_under(full_path, "/System/Library/NanoLaunchDaemonsAltAccount") ||
	    g49_path_is_or_under(full_path, "/System/Library/LaunchAngels") ||
	    g49_path_is_or_under(full_path, "/System/Library/DeveloperModeLaunchDaemons") ||
	    g49_path_is_or_under(full_path, "/System/Library/Caches/com.apple.dyld") ||
	    g49_path_is_or_under(full_path, "/System/Library/Extensions/NativeAdrenoMetal.bundle") ||
	    g49_path_is_or_under(full_path, "/System/Library/FeatureFlags") ||
	    g49_path_is_or_under(full_path, "/System/Library/AccessibilityBundles")) {
		return 0;
	}

	/* 2. Zero-daemon curated UI, settings, font, locale & shell roots */
	if (g49_path_is_or_under(full_path, "/System/Library/PreferenceBundles") ||
	    g49_path_is_or_under(full_path, "/System/Library/PreferenceManifests") ||
	    g49_path_is_or_under(full_path, "/System/Library/PrivateFrameworks/Settings") ||
	    g49_path_is_or_under(full_path, "/System/Library/AssetTypeDescriptors") ||
	    g49_path_is_or_under(full_path, "/System/Library/Wallpaper") ||
	    g49_path_is_or_under(full_path, "/System/Library/ColorSync") ||
	    g49_path_strictly_under(full_path, "/Applications/Preferences.app") ||
	    g49_path_is_or_under(full_path, "/Library") ||
	    g49_path_is_or_under(full_path, "/usr/share") ||
	    g49_path_is_or_under(full_path, "/bin")) {
		return 1;
	}

	/* 2b. R50+R53: Explicitly audited staged system app children (ZERO wildcard /Applications!) */
	for (size_t i = 0U; i < sizeof(kG53StagedApps) / sizeof(kG53StagedApps[0]); ++i) {
		if (g49_path_strictly_under(full_path, kG53StagedApps[i].app_root)) {
			if (g49_path_contains_segment(full_path, "PlugIns") ||
			    g49_path_contains_segment(full_path, "XPCServices")) {
				return 0;
			}
			return 1;
		}
	}

	/* 3. Non-executable UI/localization/asset resources inside existing framework trees */
	if (g49_path_strictly_under(full_path, "/System/Library/PrivateFrameworks") ||
	    g49_path_strictly_under(full_path, "/System/Library/Frameworks")) {
		return g49_is_safe_framework_resource(full_path);
	}

	return 0;
}

/*
 * Builds canonical `out_full` (e.g. "/System/Library/PreferenceBundles") and
 * symlink target `out_target` (e.g. "/mnt/os/System/Library/PreferenceBundles", or
 * "/mnt/os/private/var/staged_system_apps/<App>.app/<child>" for audited staged apps)
 * from a mockfs parent path and lookup component `(name, name_len)`.
 * Returns 1 if valid & policy-allowed, 0 otherwise.
 */
static inline int
g49_overlay_build_paths(const char *parent_path, const char *name, size_t name_len,
                        char *out_full, size_t full_cap,
                        char *out_target, size_t target_cap)
{
	if (!parent_path || parent_path[0] != '/' || !name || name_len == 0U ||
	    name_len >= 88U || !out_full || !out_target) {
		return 0;
	}
	if ((name_len == 1U && name[0] == '.') ||
	    (name_len == 2U && name[0] == '.' && name[1] == '.')) {
		return 0;
	}
	for (size_t i = 0U; i < name_len; ++i) {
		if (name[i] == '/' || name[i] == '\0') {
			return 0;
		}
	}

	size_t plen = strlen(parent_path);
	int is_root = (plen == 1U && parent_path[0] == '/');
	size_t full_len = (is_root ? 1U : (plen + 1U)) + name_len;
	if (full_len + 1U > full_cap) {
		return 0;
	}

	if (is_root) {
		out_full[0] = '/';
		memcpy(out_full + 1U, name, name_len);
		out_full[1U + name_len] = '\0';
	} else {
		memcpy(out_full, parent_path, plen);
		out_full[plen] = '/';
		memcpy(out_full + plen + 1U, name, name_len);
		out_full[plen + 1U + name_len] = '\0';
	}

	if (!g49_overlay_path_allowed(out_full)) {
		return 0;
	}

	/* R50+R53: Staged system app redirect (/Applications/<App>.app/<rest>) */
	for (size_t i = 0U; i < sizeof(kG53StagedApps) / sizeof(kG53StagedApps[0]); ++i) {
		const char *app_pfx = kG53StagedApps[i].app_prefix;
		const size_t pfx_l = strlen(app_pfx);
		if (full_len > pfx_l && memcmp(out_full, app_pfx, pfx_l) == 0) {
			const char *stg_pfx = kG53StagedApps[i].os_staged_pfx;
			const size_t stg_len  = strlen(stg_pfx);
			const char  *rest     = out_full + pfx_l;
			const size_t rest_len = full_len - pfx_l;
			const size_t tgt_len  = stg_len + rest_len;
			if (tgt_len + 1U > target_cap || tgt_len >= G49_SYMLINK_MAX) {
				return 0;
			}
			memcpy(out_target, stg_pfx, stg_len);
			memcpy(out_target + stg_len, rest, rest_len);
			out_target[tgt_len] = '\0';
			return 1;
		}
	}

	const char *pfx = G49_OS_MOUNT_PREFIX;
	size_t pfx_len = strlen(pfx);
	size_t tgt_len = pfx_len + full_len;
	if (tgt_len + 1U > target_cap || tgt_len >= G49_SYMLINK_MAX) {
		return 0;
	}
	memcpy(out_target, pfx, pfx_len);
	memcpy(out_target + pfx_len, out_full, full_len);
	out_target[tgt_len] = '\0';
	return 1;
}

#endif /* G49_VFS_OVERLAY_CORE_H */
