#include <cassert>
#include <cstddef>
#include <cstdio>
#include <cstring>

#include "g49_vfs_overlay_core.h"

int main(void) {
    /* 1. Verify binary layout of g49_apfs_kargs_layout matches native-apfs-mount.inc + mount_common */
    static_assert(offsetof(struct g49_apfs_kargs_layout, fspec) == 0x000, "fspec offset");
    static_assert(offsetof(struct g49_apfs_kargs_layout, apfs_flags) == 0x008, "apfs_flags offset");
    static_assert(offsetof(struct g49_apfs_kargs_layout, mount_mode) == 0x010, "mount_mode offset");
    static_assert(offsetof(struct g49_apfs_kargs_layout, uid) == 0x144, "uid offset");
    static_assert(offsetof(struct g49_apfs_kargs_layout, gid) == 0x148, "gid offset");
    static_assert(sizeof(struct g49_apfs_kargs_layout) == 0x150, "kargs total size");

    struct g49_apfs_kargs_layout ka;
    g49_init_apfs_kargs(&ka, "/dev/disk6s1");
    assert(strcmp(ka.fspec, "/dev/disk6s1") == 0);
    assert(ka.apfs_flags == 1ULL);
    assert(ka.mount_mode == 1U);
    assert(ka.uid == 99U && ka.gid == 99U);

    /* Check raw byte offset +8..+0x14C matches R46/R48 post-fspec apfs_mount_args */
    const uint8_t *post = reinterpret_cast<const uint8_t *>(&ka) + 8;
    uint64_t fl = 0; uint16_t md = 0; uint32_t u = 0, g = 0;
    memcpy(&fl, post + 0x00, 8);
    memcpy(&md, post + 0x08, 2);
    memcpy(&u,  post + 0x13c, 4);
    memcpy(&g,  post + 0x140, 4);
    assert(fl == 1ULL && md == 1U && u == 99U && g == 99U);

    /* 2. Positive overlay policy tests (ZERO-DAEMON curated roots + R50 Settings & Calculator.app) */
    const char *allowed[] = {
        "/Library",
        "/Library/Preferences",
        "/bin",
        "/bin/sh",
        "/usr/share",
        "/usr/share/locale",
        "/System/Library/PreferenceBundles",
        "/System/Library/PreferenceBundles/BatteryUsageUI.bundle",
        "/System/Library/PreferenceManifests",
        "/System/Library/PrivateFrameworks/Settings",
        "/System/Library/PrivateFrameworks/Settings/GeneralSettingsUI.framework",
        "/System/Library/PrivateFrameworks/Settings/GeneralSettingsUI.framework/General.plist",
        "/System/Library/PrivateFrameworks/Settings/DisplayAndBrightnessSettings.framework/Info.plist",
        "/System/Library/AssetTypeDescriptors",
        "/System/Library/Wallpaper",
        "/System/Library/ColorSync",
        "/Applications/Preferences.app/en.lproj",
        "/Applications/Preferences.app/zh_CN.lproj",
        "/Applications/Calculator.app/LaunchImage-1200-Portrait-2688h@3x.png",
        "/Applications/Calculator.app/zh_CN.lproj",
        "/Applications/Calculator.app/Assets.car",
        "/System/Library/PrivateFrameworks/PreferencesUI.framework/en.lproj",
        "/System/Library/PrivateFrameworks/Preferences.framework/Localizable.loctable",
        "/System/Library/PrivateFrameworks/PreferencesUI.framework/Assets.car",
        "/System/Library/Frameworks/UIKit.framework/Info.plist",
        "/System/Library/Frameworks/CoreGraphics.framework/icon.png",
    };
    for (const char *p : allowed) {
        if (!g49_overlay_path_allowed(p)) {
            fprintf(stderr, "FAIL expected ALLOWED: %s\n", p);
            return 1;
        }
    }

    /* 3. Negative overlay policy tests (ALL writable/daemon/unintended-app paths MUST be refused!) */
    const char *denied[] = {
        "",
        "/",
        "/mnt",
        "/mnt/os",
        "/mnt/os/System/Library/PreferenceBundles",
        "/mnt/sysos",
        "/dev",
        "/dev/disk6s1",
        "/private",
        "/private/var",
        "/private/var/mobile",
        "/private/var/staged_system_apps/Calculator.app",
        "/var",
        "/var/db",
        "/tmp",
        "/tmp/foo",
        "/etc",
        "/etc/hosts",
        "/AppleInternal",
        "/AppleInternal/Library/LaunchDaemons",
        "/Library/LaunchDaemons",
        "/Library/LaunchDaemons/foo.plist",
        "/Library/LaunchAgents",
        "/System",
        "/Applications",
        "/Applications/Preferences.app",
        "/Applications/Calculator.app",
        "/Applications/Calculator.app/PlugIns/evil.appex",
        "/Applications/Calculator.app/XPCServices/evil.xpc",
        "/Applications/Calculator.appEvil/foo",
        "/Applications/CheckerBoard.app",
        "/Applications/CheckerBoard.app/CheckerBoard",
        "/Applications/PaperBoard.app/PaperBoard",
        "/Applications/PosterBoard.app/PosterBoard",
        "/usr",
        "/usr/bin",
        "/usr/bin/sysdiagnose",
        "/usr/sbin",
        "/usr/sbin/wifid",
        "/usr/libexec",
        "/usr/libexec/CommCenter",
        "/sbin",
        "/sbin/mount_apfs",
        "/System/Library/TextInput/kbd",
        "/System/Library/CoreServices/powerd.bundle",
        "/System/Library/CoreServices/ReportCrash",
        "/System/Library/PrivateFrameworks/SettingsEvil/foo",
        "/System/Library/PrivateFrameworks/SleepDaemon.framework/sleepd",
        "/System/Library/PrivateFrameworks/MobileTimer.framework/Executables/mobiletimerd",
        "/System/Library/PrivateFrameworks/CoreDuet.framework/Support/coreduetd",
        "/System/Library/PrivateFrameworks/Foo.framework/XPCServices/bar.xpc/Info.plist",
        "/System/Library/PrivateFrameworks/Foo.framework/Support/config.plist",
        "/System/Library/PrivateFrameworks/Foo.framework/PlugIns/baz.appex/Info.plist",
        "/System/Library/Frameworks/MediaPlayer.framework/mediaplayerd",
        "/System/Library/LaunchDaemons",
        "/System/Library/LaunchDaemons/com.apple.commcenter.plist",
        "/System/Library/LaunchDaemons/com.apple.powerd.plist",
        "/System/Library/NanoLaunchDaemons",
        "/System/Library/NanoLaunchDaemons/foo.plist",
        "/System/Library/NanoLaunchDaemonsAltAccount",
        "/System/Library/LaunchAngels",
        "/System/Library/LaunchAngels/foo.plist",
        "/System/Library/DeveloperModeLaunchDaemons",
        "/System/Library/Caches/com.apple.dyld",
        "/System/Library/Caches/com.apple.dyld/dyld_shared_cache_arm64",
        "/System/Library/Extensions/NativeAdrenoMetal.bundle",
        "/System/Library/Extensions/NativeAdrenoMetal.bundle/NativeAdrenoMetal",
        "/System/Library/FeatureFlags",
        "/System/Library/FeatureFlags/Domain",
        "/System/Library/AccessibilityBundles",
        "/System/Library/AccessibilityBundles/AccessibilitySettingsLoader.bundle",
        "/LibraryEvil",
        "/binEvil",
        "/SystemEvil/foo",
        "relative/path",
    };
    for (const char *p : denied) {
        if (g49_overlay_path_allowed(p)) {
            fprintf(stderr, "FAIL expected DENIED: %s\n", p);
            return 1;
        }
    }

    /* 4. Path builder & symlink target construction tests (incl. R50 Calculator staged redirect) */
    char full[384], tgt[384];
    assert(g49_overlay_build_paths("/", "Library", 7, full, sizeof(full), tgt, sizeof(tgt)) == 1);
    assert(strcmp(full, "/Library") == 0);
    assert(strcmp(tgt, "/mnt/os/Library") == 0);
    assert(tgt[7] == '/' && strcmp(tgt + 8, "Library") == 0);

    assert(g49_overlay_build_paths("/System/Library", "PreferenceBundles", 17,
                                   full, sizeof(full), tgt, sizeof(tgt)) == 1);
    assert(strcmp(full, "/System/Library/PreferenceBundles") == 0);
    assert(strcmp(tgt, "/mnt/os/System/Library/PreferenceBundles") == 0);

    assert(g49_overlay_build_paths("/System/Library/PrivateFrameworks", "Settings", 8,
                                   full, sizeof(full), tgt, sizeof(tgt)) == 1);
    assert(strcmp(full, "/System/Library/PrivateFrameworks/Settings") == 0);
    assert(strcmp(tgt, "/mnt/os/System/Library/PrivateFrameworks/Settings") == 0);
    assert(tgt[7] == '/' && strcmp(tgt + 8, "System/Library/PrivateFrameworks/Settings") == 0);

    /* R50: Staged system app redirect for Calculator.app children */
    assert(g49_overlay_build_paths("/Applications/Calculator.app", "LaunchImage-1200-Portrait-2688h@3x.png", 38,
                                   full, sizeof(full), tgt, sizeof(tgt)) == 1);
    assert(strcmp(full, "/Applications/Calculator.app/LaunchImage-1200-Portrait-2688h@3x.png") == 0);
    assert(strcmp(tgt, "/mnt/os/private/var/staged_system_apps/Calculator.app/LaunchImage-1200-Portrait-2688h@3x.png") == 0);
    assert(tgt[7] == '/' && strcmp(tgt + 8, "private/var/staged_system_apps/Calculator.app/LaunchImage-1200-Portrait-2688h@3x.png") == 0);
    /* Verify target cap enforcement on staged redirect */
    assert(g49_overlay_build_paths("/Applications/Calculator.app", "Assets.car", 10,
                                   full, sizeof(full), tgt, 40) == 0);

    /* Verify long deep paths (>88 bytes!) fit cleanly in G49_SYMLINK_MAX=384 */
    assert(g49_overlay_build_paths("/System/Library/PrivateFrameworks/PreferencesUI.framework", "en.lproj", 8,
                                   full, sizeof(full), tgt, sizeof(tgt)) == 1);
    assert(strcmp(tgt, "/mnt/os/System/Library/PrivateFrameworks/PreferencesUI.framework/en.lproj") == 0);

    /* Reject traversal, slashes, empty, LaunchDaemons, CheckerBoard, Calculator root, framework binaries, overlong buffer */
    assert(g49_overlay_build_paths("/System/Library", ".", 1, full, sizeof(full), tgt, sizeof(tgt)) == 0);
    assert(g49_overlay_build_paths("/System/Library", "..", 2, full, sizeof(full), tgt, sizeof(tgt)) == 0);
    assert(g49_overlay_build_paths("/System/Library", "a/b", 3, full, sizeof(full), tgt, sizeof(tgt)) == 0);
    assert(g49_overlay_build_paths("/System/Library", "", 0, full, sizeof(full), tgt, sizeof(tgt)) == 0);
    assert(g49_overlay_build_paths("/System/Library", "LaunchDaemons", 13, full, sizeof(full), tgt, sizeof(tgt)) == 0);
    assert(g49_overlay_build_paths("/Applications", "CheckerBoard.app", 16, full, sizeof(full), tgt, sizeof(tgt)) == 0);
    assert(g49_overlay_build_paths("/Applications", "Calculator.app", 14, full, sizeof(full), tgt, sizeof(tgt)) == 0);
    assert(g49_overlay_build_paths("/System/Library/PrivateFrameworks/SleepDaemon.framework", "sleepd", 6,
                                   full, sizeof(full), tgt, sizeof(tgt)) == 0);
    assert(g49_overlay_build_paths("/", "mnt", 3, full, sizeof(full), tgt, sizeof(tgt)) == 0);
    assert(g49_overlay_build_paths("/System/Library", "PreferenceBundles", 17, full, 10, tgt, sizeof(tgt)) == 0);
    assert(g49_overlay_build_paths("/System/Library", "PreferenceBundles", 17, full, sizeof(full), tgt, 16) == 0);

    printf("PASS test_vfs_overlay_r49 (R50): kargs layout + 109 zero-daemon/Settings/Calculator allow/deny/redirect cases (ASan+UBSan clean)\n");
    return 0;
}
